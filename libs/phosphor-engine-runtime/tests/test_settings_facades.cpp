// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorConfig/IBackend.h>
#include <PhosphorConfig/JsonBackend.h>
#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/Enums.h>
#include <PhosphorEngineRuntime/PlacementCoreSettings.h>
#include <PhosphorEngineRuntime/ScrollingSettings.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SnappingSettings.h>
#include <PhosphorEngineRuntime/TilingSettings.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorZones/AssignmentEntry.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaProperty>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <memory>

using PhosphorEngineRuntime::AutotileDragBehavior;
using PhosphorEngineRuntime::AutotileInsertPosition;
using PhosphorEngineRuntime::AutotileOverflowBehavior;
using PhosphorEngineRuntime::AutotileSingleWindowAspect;
using PhosphorEngineRuntime::ConfigDefaults;
using PhosphorEngineRuntime::createConfigBackend;
using PhosphorEngineRuntime::DragModifier;
using PhosphorEngineRuntime::PlacementCoreSettings;
using PhosphorEngineRuntime::ScrollingSettings;
using PhosphorEngineRuntime::Settings;
using PhosphorEngineRuntime::SnappingOverflowBehavior;
using PhosphorEngineRuntime::SnappingSettings;
using PhosphorEngineRuntime::StickyWindowHandling;
using PhosphorEngineRuntime::TilingSettings;
using PhosphorEngineRuntime::ZoneSelectorLayoutMode;
using PhosphorEngineRuntime::ZoneSelectorPosition;
using PhosphorEngineRuntime::ZoneSelectorSizeMode;

namespace {

QJsonObject readJson(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QJsonDocument::fromJson(file.readAll()).object();
}

bool writeJson(const QString& path, const QJsonObject& obj)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    const QByteArray data = QJsonDocument(obj).toJson(QJsonDocument::Indented);
    return file.write(data) == data.size();
}

} // namespace

class TestSettingsFacades : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-settings-facades"));
    }

    void sharedBackend_atomicApplyAndDiscardAcrossAllFacades()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString configPath = dir.filePath(QStringLiteral("host/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        QTest::failOnWarning();
        std::unique_ptr<PhosphorConfig::IBackend> backend = createConfigBackend(configPath);
        QVERIFY(backend != nullptr);

        PlacementCoreSettings core(backend.get());
        SnappingSettings snapping(backend.get());
        TilingSettings tiling(backend.get());
        ScrollingSettings scrolling(backend.get());

        // Stage edits across all four facades without committing yet.
        core.setInnerGap(18);
        core.setModeEnabled(QStringLiteral("monocle"), false);
        snapping.setZoneSpanEnabled(true);
        tiling.setAutotileMasterCount(3);
        scrolling.setScrollingSmartGaps(true);

        // Uncommitted: file does not exist yet on disk.
        QVERIFY(!QFile::exists(configPath));
        QCOMPARE(core.innerGap(), 18);
        QCOMPARE(core.isModeEnabled(QStringLiteral("monocle")), false);
        QCOMPARE(snapping.zoneSpanEnabled(), true);
        QCOMPARE(tiling.autotileMasterCount(), 3);
        QCOMPARE(scrolling.scrollingSmartGaps(), true);

        // Atomic Discard reverts every facade back to defaults.
        core.reload();
        snapping.syncFromBackend();
        tiling.syncFromBackend();
        scrolling.syncFromBackend();

        QCOMPARE(core.innerGap(), ConfigDefaults::innerGap());
        QCOMPARE(core.isModeEnabled(QStringLiteral("monocle")), true);
        QCOMPARE(snapping.zoneSpanEnabled(), ConfigDefaults::zoneSpanEnabled());
        QCOMPARE(tiling.autotileMasterCount(), ConfigDefaults::autotileMasterCount());
        QCOMPARE(scrolling.scrollingSmartGaps(), ConfigDefaults::scrollingSmartGaps());

        // Re-apply edits across all four facades and commit atomically once.
        core.setInnerGap(22);
        core.setModeEnabled(QStringLiteral("monocle"), false);
        snapping.setZoneSpanEnabled(true);
        tiling.setAutotileMasterCount(2);
        scrolling.setScrollingSmartGaps(true);
        QVERIFY(core.save());
        QVERIFY(QFile::exists(configPath));

        // Fresh backend and facades read back every committed value.
        std::unique_ptr<PhosphorConfig::IBackend> freshBackend = createConfigBackend(configPath);
        PlacementCoreSettings freshCore(freshBackend.get());
        SnappingSettings freshSnapping(freshBackend.get());
        TilingSettings freshTiling(freshBackend.get());
        ScrollingSettings freshScrolling(freshBackend.get());

        QCOMPARE(freshCore.innerGap(), 22);
        QCOMPARE(freshCore.isModeEnabled(QStringLiteral("monocle")), false);
        QCOMPARE(freshSnapping.zoneSpanEnabled(), true);
        QCOMPARE(freshTiling.autotileMasterCount(), 2);
        QCOMPARE(freshScrolling.scrollingSmartGaps(), true);
    }

    void allFourFacades_everyPropertyRoundTripsWithoutWarnings()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString configPath = dir.filePath(QStringLiteral("roundtrip/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        QTest::failOnWarning();
        std::unique_ptr<PhosphorConfig::IBackend> backend = createConfigBackend(configPath);
        QVERIFY(backend != nullptr);

        PlacementCoreSettings core(backend.get());
        SnappingSettings snapping(backend.get());
        TilingSettings tiling(backend.get());
        ScrollingSettings scrolling(backend.get());

        // PlacementCoreSettings — every property.
        const QUuid layoutUuid = QUuid::createUuid();
        core.setModeEnabled(QStringLiteral("monocle"), false);
        core.setInnerGap(14);
        core.setOuterGap(20);
        core.setUsePerSideOuterGap(!ConfigDefaults::usePerSideOuterGap());
        core.setOuterGapTop(11);
        core.setOuterGapBottom(12);
        core.setOuterGapLeft(13);
        core.setOuterGapRight(15);
        // Unbraced UUID normalizes to braced form; NoSnappingLayout passes through.
        core.setDefaultLayoutId(layoutUuid.toString(QUuid::WithoutBraces));
        QCOMPARE(core.defaultLayoutId(), layoutUuid.toString());
        core.setDefaultLayoutId(QString(PhosphorZones::NoSnappingLayout));
        QCOMPARE(core.defaultLayoutId(), QString(PhosphorZones::NoSnappingLayout));
        core.setDefaultLayoutId(layoutUuid.toString());
        core.setSuppressDefaultLayoutAssignment(!ConfigDefaults::suppressDefaultLayoutAssignment());
        core.setSessionOnlyLayoutSwitches(!ConfigDefaults::sessionOnlyLayoutSwitches());
        core.setShowOsd(!ConfigDefaults::showOsd());
        core.setShowOsdOnLayoutSwitch(!ConfigDefaults::showOsdOnLayoutSwitch());
        core.setShowOsdOnDesktopSwitch(!ConfigDefaults::showOsdOnDesktopSwitch());
        core.setShowNavigationOsd(!ConfigDefaults::showNavigationOsd());
        core.setMinimumWindowWidth(320);
        core.setMinimumWindowHeight(240);
        core.setPollIntervalMs(75);
        core.setMinimumZoneSizePx(80);
        core.setMinimumZoneDisplaySizePx(24);
        core.setAnimationsEnabled(!ConfigDefaults::animationsEnabled());
        core.setGesturesEnabled(!ConfigDefaults::gesturesEnabled());
        core.setShowWindowBorder(!ConfigDefaults::showWindowBorder());
        core.setWindowBorderWidth(5);
        core.setWindowBorderRadius(10);
        core.setHideWindowTitleBars(!ConfigDefaults::hideWindowTitleBars());

        // SnappingSettings — every property (including fixed groups and enum Q_PROPERTYs).
        const QVariantList customTriggers = ConfigDefaults::makeSingleTriggerList(static_cast<int>(DragModifier::Meta));
        snapping.setSnappingEnabled(!ConfigDefaults::snappingEnabled());
        snapping.setDragActivationTriggers(customTriggers);
        snapping.setToggleActivation(!ConfigDefaults::toggleActivation());
        snapping.setDragActivationGraceMs(250);
        snapping.setZoneSpanEnabled(!ConfigDefaults::zoneSpanEnabled());
        snapping.setZoneSpanTriggers(customTriggers);
        snapping.setZoneSpanToggleMode(!ConfigDefaults::zoneSpanToggleMode());
        snapping.setZoneSpanGraceMs(260);
        snapping.setShowZonesOnAllMonitors(!ConfigDefaults::showOnAllMonitors());
        snapping.setShowZoneNumbers(!ConfigDefaults::showNumbers());
        snapping.setFlashZonesOnSwitch(!ConfigDefaults::flashOnSwitch());
        snapping.setAdjacentThreshold(30);
        snapping.setKeepWindowsInZonesOnResolutionChange(!ConfigDefaults::keepWindowsInZonesOnResolutionChange());
        snapping.setMoveNewWindowsToLastZone(!ConfigDefaults::moveNewWindowsToLastZone());
        snapping.setRestoreOriginalSizeOnUnsnap(!ConfigDefaults::restoreOriginalSizeOnUnsnap());
        snapping.setSnappingStickyWindowHandling(StickyWindowHandling::IgnoreAll);
        snapping.setSnappingOverflowBehavior(SnappingOverflowBehavior::NextScreen);
        snapping.setSnappingOverflowFollowWindow(!ConfigDefaults::snappingOverflowFollowWindow());
        snapping.setRestoreWindowsToZonesOnLogin(!ConfigDefaults::restoreWindowsToZonesOnLogin());
        snapping.setSnappingRestoreFloatedWindowsOnLogin(!ConfigDefaults::snappingRestoreFloatedWindowsOnLogin());
        snapping.setSnappingKeepFloatingAbove(!ConfigDefaults::snappingKeepFloatingAbove());
        snapping.setSnapUnfloatFallbackToZone(!ConfigDefaults::snapUnfloatFallbackToZone());
        snapping.setAutoAssignAllLayouts(!ConfigDefaults::autoAssignAllLayouts());
        snapping.setFilterLayoutsByAspectRatio(!ConfigDefaults::filterLayoutsByAspectRatio());
        snapping.setSnappingFocusNewWindows(!ConfigDefaults::snappingFocusNewWindows());
        snapping.setSnappingFocusFollowsMouse(!ConfigDefaults::snappingFocusFollowsMouse());
        snapping.setSnapAssistFeatureEnabled(!ConfigDefaults::snapAssistFeatureEnabled());
        snapping.setSnapAssistEnabled(!ConfigDefaults::snapAssistEnabled());
        snapping.setSnapAssistTriggers(customTriggers);
        snapping.setSnapAssistGraceMs(270);
        snapping.setZoneSelectorEnabled(!ConfigDefaults::zoneSelectorEnabled());
        snapping.setZoneSelectorTriggerDistance(90);
        snapping.setZoneSelectorPosition(ZoneSelectorPosition::BottomLeft);
        snapping.setZoneSelectorLayoutMode(ZoneSelectorLayoutMode::Horizontal);
        snapping.setZoneSelectorSizeMode(ZoneSelectorSizeMode::Manual);
        snapping.setSnappingLayoutOrder({QStringLiteral("layout-b"), QStringLiteral("layout-a")});

        // TilingSettings — every property.
        tiling.setAutotileEnabled(!ConfigDefaults::autotileEnabled());
        tiling.setDefaultAutotileAlgorithm(QStringLiteral("bsp"));
        tiling.setAutotileSplitRatio(0.62);
        tiling.setAutotileSplitRatioStep(0.08);
        tiling.setAutotileMasterCount(3);
        tiling.setAutotileMaxWindows(12);
        tiling.setAutotilePerAlgorithmSettings(
            QVariantMap{{QStringLiteral("master-stack"), QVariantMap{{QStringLiteral("splitRatio"), 0.55}}}});
        tiling.setAutotileSingleWindowAspect(AutotileSingleWindowAspect::Widescreen);
        tiling.setAutotileInsertPosition(AutotileInsertPosition::AfterFocused);
        tiling.setAutotileFocusNewWindows(!ConfigDefaults::autotileFocusNewWindows());
        tiling.setAutotileFocusFollowsMouse(!ConfigDefaults::autotileFocusFollowsMouse());
        tiling.setAutotileSmartGaps(!ConfigDefaults::autotileSmartGaps());
        tiling.setAutotileRespectMinimumSize(!ConfigDefaults::autotileRespectMinimumSize());
        tiling.setAutotileRestoreFloatedWindowsOnLogin(!ConfigDefaults::autotileRestoreFloatedWindowsOnLogin());
        tiling.setAutotileKeepFloatingAbove(!ConfigDefaults::autotileKeepFloatingAbove());
        tiling.setAutotileStickyWindowHandling(StickyWindowHandling::IgnoreAll);
        tiling.setAutotileDragBehavior(AutotileDragBehavior::Reorder);
        tiling.setAutotileOverflowBehavior(AutotileOverflowBehavior::NextDesktop);
        tiling.setAutotileOverflowFollowWindow(!ConfigDefaults::autotileOverflowFollowWindow());
        tiling.setAutotileDragInsertTriggers(customTriggers);
        tiling.setAutotileDragInsertToggle(!ConfigDefaults::autotileDragInsertToggle());
        tiling.setAutotileDragInsertGraceMs(280);
        tiling.setTilingAlgorithmOrder({QStringLiteral("dwindle"), QStringLiteral("master-stack")});

        // ScrollingSettings — every property.
        scrolling.setScrollingEnabled(!ConfigDefaults::scrollingEnabled());
        scrolling.setScrollingCenterFocusedColumn(ConfigDefaults::scrollingCenterFocusedColumnAlways());
        scrolling.setScrollingStripAxis(ConfigDefaults::scrollingStripAxisVertical());
        scrolling.setScrollingAlwaysCenterSingleColumn(!ConfigDefaults::scrollingAlwaysCenterSingleColumn());
        scrolling.setScrollingCropStraddlers(!ConfigDefaults::scrollingCropStraddlers());
        scrolling.setScrollingDefaultColumnWidthKind(ConfigDefaults::scrollingWidthKindFixed());
        scrolling.setScrollingDefaultColumnWidthValue(720.0);
        scrolling.setScrollingDefaultColumnDisplay(ConfigDefaults::scrollingColumnDisplayTabbed());
        scrolling.setScrollingFocusNewWindows(!ConfigDefaults::scrollingFocusNewWindows());
        scrolling.setScrollingFocusFollowsMouse(!ConfigDefaults::scrollingFocusFollowsMouse());
        scrolling.setScrollingSmartGaps(!ConfigDefaults::scrollingSmartGaps());
        scrolling.setScrollingGroupSameAppAsTabs(!ConfigDefaults::scrollingGroupSameAppAsTabs());
        scrolling.setScrollingDropSideLinks(!ConfigDefaults::scrollingDropSideLinks());
        scrolling.setScrollingRestoreFloatedWindowsOnLogin(!ConfigDefaults::scrollingRestoreFloatedWindowsOnLogin());
        scrolling.setScrollingKeepFloatingAbove(!ConfigDefaults::scrollingKeepFloatingAbove());
        scrolling.setScrollingDragInsertTriggers(customTriggers);
        scrolling.setScrollingDragInsertToggle(!ConfigDefaults::scrollingDragInsertToggle());
        scrolling.setScrollingDragInsertGraceMs(290);
        scrolling.setScrollingTabIndicatorEnabled(!ConfigDefaults::scrollingTabIndicatorEnabled());
        scrolling.setScrollingTabIndicatorStyle(ConfigDefaults::scrollingTabIndicatorStyleChips());
        scrolling.setScrollingDropIndicatorEnabled(!ConfigDefaults::scrollingDropIndicatorEnabled());
        scrolling.setScrollingZoneSelectorEnabled(!ConfigDefaults::scrollingZoneSelectorEnabled());
        scrolling.setScrollingZoneSelectorTriggerDistance(88);
        scrolling.setScrollingZoneSelectorPosition(ZoneSelectorPosition::Right);
        scrolling.setScrollingTemplateOrder({QStringLiteral("tmpl-2"), QStringLiteral("tmpl-1")});

        QVERIFY(core.save());

        // Reload through a fresh backend and verify every property matches both
        // on the fresh facades AND on monolithic Settings (confirming group parity).
        std::unique_ptr<PhosphorConfig::IBackend> freshBackend = createConfigBackend(configPath);
        PlacementCoreSettings fc(freshBackend.get());
        SnappingSettings fs(freshBackend.get());
        TilingSettings ft(freshBackend.get());
        ScrollingSettings fsc(freshBackend.get());
        Settings mono(freshBackend.get(), nullptr, nullptr, nullptr);

        // PlacementCoreSettings parity
        QCOMPARE(fc.innerGap(), 14);
        QCOMPARE(fc.outerGap(), 20);
        QCOMPARE(fc.usePerSideOuterGap(), !ConfigDefaults::usePerSideOuterGap());
        QCOMPARE(fc.outerGapTop(), 11);
        QCOMPARE(fc.outerGapBottom(), 12);
        QCOMPARE(fc.outerGapLeft(), 13);
        QCOMPARE(fc.outerGapRight(), 15);
        QCOMPARE(fc.defaultLayoutId(), layoutUuid.toString());
        QCOMPARE(mono.defaultLayoutId(), layoutUuid.toString());
        QCOMPARE(fc.suppressDefaultLayoutAssignment(), !ConfigDefaults::suppressDefaultLayoutAssignment());
        QCOMPARE(mono.suppressDefaultLayoutAssignment(), fc.suppressDefaultLayoutAssignment());
        QCOMPARE(fc.sessionOnlyLayoutSwitches(), !ConfigDefaults::sessionOnlyLayoutSwitches());
        QCOMPARE(mono.sessionOnlyLayoutSwitches(), fc.sessionOnlyLayoutSwitches());
        QCOMPARE(fc.showOsd(), !ConfigDefaults::showOsd());
        QCOMPARE(fc.showOsdOnLayoutSwitch(), !ConfigDefaults::showOsdOnLayoutSwitch());
        QCOMPARE(fc.showOsdOnDesktopSwitch(), !ConfigDefaults::showOsdOnDesktopSwitch());
        QCOMPARE(fc.showNavigationOsd(), !ConfigDefaults::showNavigationOsd());
        QCOMPARE(fc.minimumWindowWidth(), 320);
        QCOMPARE(fc.minimumWindowHeight(), 240);
        QCOMPARE(fc.pollIntervalMs(), 75);
        QCOMPARE(fc.minimumZoneSizePx(), 80);
        QCOMPARE(fc.minimumZoneDisplaySizePx(), 24);
        QCOMPARE(fc.animationsEnabled(), !ConfigDefaults::animationsEnabled());
        QCOMPARE(fc.gesturesEnabled(), !ConfigDefaults::gesturesEnabled());
        QCOMPARE(fc.showWindowBorder(), !ConfigDefaults::showWindowBorder());
        QCOMPARE(fc.windowBorderWidth(), 5);
        QCOMPARE(fc.windowBorderRadius(), 10);
        QCOMPARE(fc.hideWindowTitleBars(), !ConfigDefaults::hideWindowTitleBars());

        // SnappingSettings parity
        QCOMPARE(fs.snappingEnabled(), !ConfigDefaults::snappingEnabled());
        QCOMPARE(fs.dragActivationTriggers(), customTriggers);
        QCOMPARE(fs.toggleActivation(), !ConfigDefaults::toggleActivation());
        QCOMPARE(fs.dragActivationGraceMs(), 250);
        QCOMPARE(fs.zoneSpanEnabled(), !ConfigDefaults::zoneSpanEnabled());
        QCOMPARE(fs.zoneSpanTriggers(), customTriggers);
        QCOMPARE(fs.zoneSpanToggleMode(), !ConfigDefaults::zoneSpanToggleMode());
        QCOMPARE(fs.zoneSpanGraceMs(), 260);
        QCOMPARE(fs.showZonesOnAllMonitors(), !ConfigDefaults::showOnAllMonitors());
        QCOMPARE(fs.showZoneNumbers(), !ConfigDefaults::showNumbers());
        QCOMPARE(mono.showZoneNumbers(), fs.showZoneNumbers());
        QCOMPARE(fs.flashZonesOnSwitch(), !ConfigDefaults::flashOnSwitch());
        QCOMPARE(fs.adjacentThreshold(), 30);
        QCOMPARE(fs.keepWindowsInZonesOnResolutionChange(), !ConfigDefaults::keepWindowsInZonesOnResolutionChange());
        QCOMPARE(fs.moveNewWindowsToLastZone(), !ConfigDefaults::moveNewWindowsToLastZone());
        QCOMPARE(fs.restoreOriginalSizeOnUnsnap(), !ConfigDefaults::restoreOriginalSizeOnUnsnap());
        QCOMPARE(fs.snappingStickyWindowHandling(), StickyWindowHandling::IgnoreAll);
        QCOMPARE(fs.snappingOverflowBehavior(), SnappingOverflowBehavior::NextScreen);
        QCOMPARE(fs.snappingOverflowFollowWindow(), !ConfigDefaults::snappingOverflowFollowWindow());
        QCOMPARE(fs.restoreWindowsToZonesOnLogin(), !ConfigDefaults::restoreWindowsToZonesOnLogin());
        QCOMPARE(fs.snappingRestoreFloatedWindowsOnLogin(), !ConfigDefaults::snappingRestoreFloatedWindowsOnLogin());
        QCOMPARE(fs.snappingKeepFloatingAbove(), !ConfigDefaults::snappingKeepFloatingAbove());
        QCOMPARE(fs.snapUnfloatFallbackToZone(), !ConfigDefaults::snapUnfloatFallbackToZone());
        QCOMPARE(fs.autoAssignAllLayouts(), !ConfigDefaults::autoAssignAllLayouts());
        QCOMPARE(fs.filterLayoutsByAspectRatio(), !ConfigDefaults::filterLayoutsByAspectRatio());
        QCOMPARE(mono.filterLayoutsByAspectRatio(), fs.filterLayoutsByAspectRatio());
        QCOMPARE(fs.snappingFocusNewWindows(), !ConfigDefaults::snappingFocusNewWindows());
        QCOMPARE(mono.snappingFocusNewWindows(), fs.snappingFocusNewWindows());
        QCOMPARE(fs.snappingFocusFollowsMouse(), !ConfigDefaults::snappingFocusFollowsMouse());
        QCOMPARE(mono.snappingFocusFollowsMouse(), fs.snappingFocusFollowsMouse());
        QCOMPARE(fs.snapAssistFeatureEnabled(), !ConfigDefaults::snapAssistFeatureEnabled());
        QCOMPARE(fs.snapAssistEnabled(), !ConfigDefaults::snapAssistEnabled());
        QCOMPARE(fs.snapAssistTriggers(), customTriggers);
        QCOMPARE(fs.snapAssistGraceMs(), 270);
        QCOMPARE(fs.zoneSelectorEnabled(), !ConfigDefaults::zoneSelectorEnabled());
        QCOMPARE(fs.zoneSelectorTriggerDistance(), 90);
        QCOMPARE(fs.zoneSelectorPosition(), ZoneSelectorPosition::BottomLeft);
        QCOMPARE(fs.zoneSelectorLayoutMode(), ZoneSelectorLayoutMode::Horizontal);
        QCOMPARE(fs.zoneSelectorSizeMode(), ZoneSelectorSizeMode::Manual);
        QCOMPARE(fs.snappingLayoutOrder(), QStringList({QStringLiteral("layout-b"), QStringLiteral("layout-a")}));

        // TilingSettings parity
        QCOMPARE(ft.autotileEnabled(), !ConfigDefaults::autotileEnabled());
        QCOMPARE(ft.defaultAutotileAlgorithm(), QStringLiteral("bsp"));
        QVERIFY(qFuzzyCompare(ft.autotileSplitRatio(), 0.62));
        QVERIFY(qFuzzyCompare(ft.autotileSplitRatioStep(), 0.08));
        QCOMPARE(ft.autotileMasterCount(), 3);
        QCOMPARE(ft.autotileMaxWindows(), 12);
        QVERIFY(ft.autotilePerAlgorithmSettings().contains(QStringLiteral("master-stack")));
        QCOMPARE(ft.autotileSingleWindowAspect(), AutotileSingleWindowAspect::Widescreen);
        QCOMPARE(ft.autotileInsertPosition(), AutotileInsertPosition::AfterFocused);
        QCOMPARE(ft.autotileFocusNewWindows(), !ConfigDefaults::autotileFocusNewWindows());
        QCOMPARE(ft.autotileFocusFollowsMouse(), !ConfigDefaults::autotileFocusFollowsMouse());
        QCOMPARE(ft.autotileSmartGaps(), !ConfigDefaults::autotileSmartGaps());
        QCOMPARE(ft.autotileRespectMinimumSize(), !ConfigDefaults::autotileRespectMinimumSize());
        QCOMPARE(ft.autotileRestoreFloatedWindowsOnLogin(), !ConfigDefaults::autotileRestoreFloatedWindowsOnLogin());
        QCOMPARE(ft.autotileKeepFloatingAbove(), !ConfigDefaults::autotileKeepFloatingAbove());
        QCOMPARE(ft.autotileStickyWindowHandling(), StickyWindowHandling::IgnoreAll);
        QCOMPARE(ft.autotileDragBehavior(), AutotileDragBehavior::Reorder);
        QCOMPARE(ft.autotileOverflowBehavior(), AutotileOverflowBehavior::NextDesktop);
        QCOMPARE(ft.autotileOverflowFollowWindow(), !ConfigDefaults::autotileOverflowFollowWindow());
        QCOMPARE(ft.autotileDragInsertTriggers(), customTriggers);
        QCOMPARE(ft.autotileDragInsertToggle(), !ConfigDefaults::autotileDragInsertToggle());
        QCOMPARE(ft.autotileDragInsertGraceMs(), 280);
        QCOMPARE(ft.tilingAlgorithmOrder(), QStringList({QStringLiteral("dwindle"), QStringLiteral("master-stack")}));

        // ScrollingSettings parity
        QCOMPARE(fsc.scrollingEnabled(), !ConfigDefaults::scrollingEnabled());
        QCOMPARE(fsc.scrollingCenterFocusedColumn(), ConfigDefaults::scrollingCenterFocusedColumnAlways());
        QCOMPARE(fsc.scrollingStripAxis(), ConfigDefaults::scrollingStripAxisVertical());
        QCOMPARE(fsc.scrollingAlwaysCenterSingleColumn(), !ConfigDefaults::scrollingAlwaysCenterSingleColumn());
        QCOMPARE(fsc.scrollingCropStraddlers(), !ConfigDefaults::scrollingCropStraddlers());
        QCOMPARE(fsc.scrollingDefaultColumnWidthKind(), ConfigDefaults::scrollingWidthKindFixed());
        QVERIFY(qFuzzyCompare(fsc.scrollingDefaultColumnWidthValue(), 720.0));
        QCOMPARE(fsc.scrollingDefaultColumnDisplay(), ConfigDefaults::scrollingColumnDisplayTabbed());
        QCOMPARE(fsc.scrollingFocusNewWindows(), !ConfigDefaults::scrollingFocusNewWindows());
        QCOMPARE(fsc.scrollingFocusFollowsMouse(), !ConfigDefaults::scrollingFocusFollowsMouse());
        QCOMPARE(fsc.scrollingSmartGaps(), !ConfigDefaults::scrollingSmartGaps());
        QCOMPARE(fsc.scrollingGroupSameAppAsTabs(), !ConfigDefaults::scrollingGroupSameAppAsTabs());
        QCOMPARE(fsc.scrollingDropSideLinks(), !ConfigDefaults::scrollingDropSideLinks());
        QCOMPARE(fsc.scrollingRestoreFloatedWindowsOnLogin(), !ConfigDefaults::scrollingRestoreFloatedWindowsOnLogin());
        QCOMPARE(fsc.scrollingKeepFloatingAbove(), !ConfigDefaults::scrollingKeepFloatingAbove());
        QCOMPARE(fsc.scrollingDragInsertTriggers(), customTriggers);
        QCOMPARE(fsc.scrollingDragInsertToggle(), !ConfigDefaults::scrollingDragInsertToggle());
        QCOMPARE(fsc.scrollingDragInsertGraceMs(), 290);
        QCOMPARE(fsc.scrollingTabIndicatorEnabled(), !ConfigDefaults::scrollingTabIndicatorEnabled());
        QCOMPARE(fsc.scrollingTabIndicatorStyle(), ConfigDefaults::scrollingTabIndicatorStyleChips());
        QCOMPARE(fsc.scrollingDropIndicatorEnabled(), !ConfigDefaults::scrollingDropIndicatorEnabled());
        QCOMPARE(fsc.scrollingZoneSelectorEnabled(), !ConfigDefaults::scrollingZoneSelectorEnabled());
        QCOMPARE(fsc.scrollingZoneSelectorTriggerDistance(), 88);
        QCOMPARE(fsc.scrollingZoneSelectorPosition(), ZoneSelectorPosition::Right);
        QCOMPARE(fsc.scrollingTemplateOrder(), QStringList({QStringLiteral("tmpl-2"), QStringLiteral("tmpl-1")}));

        // Verify newly added Q_PROPERTYs emit their NOTIFY signals on syncFromBackend().
        QSignalSpy stickySpy(&fs, &SnappingSettings::snappingStickyWindowHandlingChanged);
        QSignalSpy overflowSpy(&fs, &SnappingSettings::snappingOverflowBehaviorChanged);
        QSignalSpy followSpy(&fs, &SnappingSettings::snappingOverflowFollowWindowChanged);
        QSignalSpy posSpy(&fs, &SnappingSettings::zoneSelectorPositionChanged);
        QSignalSpy layoutModeSpy(&fs, &SnappingSettings::zoneSelectorLayoutModeChanged);
        QSignalSpy sizeModeSpy(&fs, &SnappingSettings::zoneSelectorSizeModeChanged);
        QSignalSpy aspectSpy(&ft, &TilingSettings::autotileSingleWindowAspectChanged);
        QSignalSpy insertSpy(&ft, &TilingSettings::autotileInsertPositionChanged);
        QSignalSpy tStickySpy(&ft, &TilingSettings::autotileStickyWindowHandlingChanged);
        QSignalSpy dragSpy(&ft, &TilingSettings::autotileDragBehaviorChanged);
        QSignalSpy tOverflowSpy(&ft, &TilingSettings::autotileOverflowBehaviorChanged);
        QSignalSpy scrollPosSpy(&fsc, &ScrollingSettings::scrollingZoneSelectorPositionChanged);

        QVERIFY(QFile::remove(configPath));
        fc.reload();
        fs.syncFromBackend();
        ft.syncFromBackend();
        fsc.syncFromBackend();

        QCOMPARE(stickySpy.count(), 1);
        QCOMPARE(overflowSpy.count(), 1);
        QCOMPARE(followSpy.count(), 1);
        QCOMPARE(posSpy.count(), 1);
        QCOMPARE(layoutModeSpy.count(), 1);
        QCOMPARE(sizeModeSpy.count(), 1);
        QCOMPARE(aspectSpy.count(), 1);
        QCOMPARE(insertSpy.count(), 1);
        QCOMPARE(tStickySpy.count(), 1);
        QCOMPARE(dragSpy.count(), 1);
        QCOMPARE(tOverflowSpy.count(), 1);
        QCOMPARE(scrollPosSpy.count(), 1);
    }

    void defaultLayoutId_rejectsMalformedUuidWithoutClobbering()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString configPath = dir.filePath(QStringLiteral("uuid/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        std::unique_ptr<PhosphorConfig::IBackend> backend = createConfigBackend(configPath);
        PlacementCoreSettings core(backend.get());
        const QUuid valid = QUuid::createUuid();
        core.setDefaultLayoutId(valid.toString());
        QCOMPARE(core.defaultLayoutId(), valid.toString());

        QSignalSpy spy(&core, &PlacementCoreSettings::defaultLayoutIdChanged);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("Invalid UUID string in config")));
        core.setDefaultLayoutId(QStringLiteral("not-a-uuid"));
        QCOMPARE(spy.count(), 0);
        QCOMPARE(core.defaultLayoutId(), valid.toString());
    }

    void enabledModes_syncsBidirectionallyWithLegacySwitchesAndCustomModes()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString configPath = dir.filePath(QStringLiteral("modes/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        std::unique_ptr<PhosphorConfig::IBackend> backend = createConfigBackend(configPath);
        PlacementCoreSettings core(backend.get());
        SnappingSettings snapping(backend.get());
        TilingSettings tiling(backend.get());
        ScrollingSettings scrolling(backend.get());

        // Defaults: all built-in modes enabled, unknown mode respects defaultEnabled.
        QCOMPARE(core.isModeEnabled(QString(PhosphorLayout::ModeId::Snapping)), true);
        QCOMPARE(core.isModeEnabled(QString(PhosphorLayout::ModeId::Autotile)), true);
        QCOMPARE(core.isModeEnabled(QString(PhosphorLayout::ModeId::Scrolling)), true);
        QCOMPARE(core.isModeEnabled(QStringLiteral("columns"), true), true);
        QCOMPARE(core.isModeEnabled(QStringLiteral("columns"), false), false);

        // Sparse no-op: setting a built-in mode to its current default does not write Placement.EnabledModes.
        QSignalSpy sparseSpy(&core, &PlacementCoreSettings::modeEnabledChanged);
        QSignalSpy sparseMapSpy(&core, &PlacementCoreSettings::enabledModesChanged);
        core.setModeEnabled(QString(PhosphorLayout::ModeId::Snapping), true);
        QCOMPARE(sparseSpy.count(), 0);
        QCOMPARE(sparseMapSpy.count(), 0);
        QVERIFY(core.enabledModes().isEmpty());

        // Legacy toggle through SnappingSettings is immediately visible to PlacementCoreSettings,
        // and syncFromBackend replays modeEnabledChanged even for legacy-only flips.
        QSignalSpy coreModeSpy(&core, &PlacementCoreSettings::modeEnabledChanged);
        QSignalSpy coreSettingsSpy(&core, &PlacementCoreSettings::settingsChanged);
        snapping.setSnappingEnabled(false);
        QCOMPARE(core.isModeEnabled(QString(PhosphorLayout::ModeId::Snapping)), false);
        core.syncFromBackend();
        QCOMPARE(coreModeSpy.count(), 1);
        QCOMPARE(coreModeSpy.at(0).at(0).toString(), QString(PhosphorLayout::ModeId::Snapping));
        QCOMPARE(coreModeSpy.at(0).at(1).toBool(), false);
        QCOMPARE(coreSettingsSpy.count(), 1);

        // clearModeEnabled also clears legacy-only built-in switches.
        coreModeSpy.clear();
        core.clearModeEnabled(QString(PhosphorLayout::ModeId::Snapping));
        QCOMPARE(core.isModeEnabled(QString(PhosphorLayout::ModeId::Snapping)), true);
        QCOMPARE(snapping.snappingEnabled(), true);
        QCOMPARE(coreModeSpy.count(), 1);
        QCOMPARE(coreModeSpy.at(0).at(1).toBool(), true);

        // Toggle through PlacementCoreSettings::setModeEnabled updates both Placement.EnabledModes and legacy key.
        coreModeSpy.clear();
        core.setModeEnabled(QString(PhosphorLayout::ModeId::Autotile), false);
        QCOMPARE(coreModeSpy.count(), 1);
        QCOMPARE(coreModeSpy.at(0).at(0).toString(), QString(PhosphorLayout::ModeId::Autotile));
        QCOMPARE(coreModeSpy.at(0).at(1).toBool(), false);
        QCOMPARE(tiling.autotileEnabled(), false);

        // Flipping back through TilingSettings keeps Placement.EnabledModes.autotile in sync.
        tiling.setAutotileEnabled(true);
        QCOMPARE(core.isModeEnabled(QString(PhosphorLayout::ModeId::Autotile)), true);
        QCOMPARE(core.enabledModes().value(QString(PhosphorLayout::ModeId::Autotile)).toBool(), true);

        // Scrolling mode sync through PlacementCoreSettings.
        core.setModeEnabled(QString(PhosphorLayout::ModeId::Scrolling), false);
        QCOMPARE(scrolling.scrollingEnabled(), false);

        // Custom mode persists under Placement.EnabledModes.<modeId>.
        core.setModeEnabled(QStringLiteral("monocle"), false);
        core.setModeEnabled(QStringLiteral("columns"), true);
        // Invalid mode id is ignored.
        core.setModeEnabled(QStringLiteral("Bad_Mode!"), false);
        QVERIFY(!core.enabledModes().contains(QStringLiteral("Bad_Mode!")));
        QCOMPARE(core.isModeEnabled(QStringLiteral("Bad_Mode!"), true), false);

        QVERIFY(core.save());
        const QJsonObject root = readJson(configPath);
        const QJsonObject enabledModes =
            root.value(QStringLiteral("Placement")).toObject().value(QStringLiteral("EnabledModes")).toObject();
        QCOMPARE(enabledModes.value(QStringLiteral("monocle")).toBool(true), false);
        QCOMPARE(enabledModes.value(QStringLiteral("columns")).toBool(false), true);
        QCOMPARE(enabledModes.value(QString(PhosphorLayout::ModeId::Scrolling)).toBool(true), false);
    }

    void enabledModes_precedenceReconcilesConflictsAcrossLoadOverlayAndSetters()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString configPath = dir.filePath(QStringLiteral("conflict/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        // Hand-edited config with split-brain conflict: Placement.EnabledModes says false,
        // legacy Snapping.Enabled says true. Placement.EnabledModes must win everywhere.
        QJsonObject doc;
        doc.insert(QStringLiteral("_version"), PhosphorEngineRuntime::configSchemaVersion());
        doc.insert(QStringLiteral("Placement"),
                   QJsonObject{{QStringLiteral("EnabledModes"), QJsonObject{{QStringLiteral("snapping"), false}}}});
        doc.insert(QStringLiteral("Snapping"), QJsonObject{{QStringLiteral("Enabled"), true}});
        QVERIFY(writeJson(configPath, doc));

        std::unique_ptr<PhosphorConfig::IBackend> facadeBackend = createConfigBackend(configPath);
        SnappingSettings snapping(facadeBackend.get());
        QCOMPARE(snapping.snappingEnabled(), false);

        // Resolving the conflict to true through SnappingSettings must update Placement.EnabledModes and emit.
        QSignalSpy snapSpy(&snapping, &SnappingSettings::snappingEnabledChanged);
        snapping.setSnappingEnabled(true);
        QCOMPARE(snapping.snappingEnabled(), true);
        QCOMPARE(snapSpy.count(), 1);

        // Monolithic Settings reconciles the conflict in memory on load (before captureBaseline).
        std::unique_ptr<PhosphorConfig::IBackend> settingsBackend = createConfigBackend(configPath);
        Settings settings(settingsBackend.get(), nullptr, nullptr, nullptr);
        QCOMPARE(settings.snappingEnabled(), false);
        QCOMPARE(settings.isModeEnabled(QString(PhosphorLayout::ModeId::Snapping)), false);
        QVERIFY(!settings.hasModifiedKeys());

        // setValue / resetKeys / discardKeys keep the pair synchronized.
        QSignalSpy modeSpy(&settings, &Settings::modeEnabledChanged);
        QVERIFY(settings.setValue(ConfigDefaults::snappingGroup(), ConfigDefaults::enabledKey(), true));
        QCOMPARE(settings.snappingEnabled(), true);
        QCOMPARE(settings.enabledModes().value(QString(PhosphorLayout::ModeId::Snapping)).toBool(), true);
        QCOMPARE(modeSpy.count(), 1);

        // Discard reverts both Snapping.Enabled and Placement.EnabledModes.snapping back to baseline (false).
        modeSpy.clear();
        settings.discardKeys({{ConfigDefaults::snappingGroup(), ConfigDefaults::enabledKey()}});
        QCOMPARE(settings.snappingEnabled(), false);
        QCOMPARE(settings.isModeEnabled(QString(PhosphorLayout::ModeId::Snapping)), false);
        QCOMPARE(modeSpy.count(), 1);
        QCOMPARE(modeSpy.at(0).at(1).toBool(), false);

        // Reset resets both Snapping.Enabled and removes Placement.EnabledModes.snapping.
        modeSpy.clear();
        settings.resetKeys({{ConfigDefaults::snappingGroup(), ConfigDefaults::enabledKey()}});
        QCOMPARE(settings.snappingEnabled(), true);
        QVERIFY(!settings.enabledModes().contains(QString(PhosphorLayout::ModeId::Snapping)));
        QCOMPARE(modeSpy.count(), 1);
        QCOMPARE(modeSpy.at(0).at(1).toBool(), true);

        // applyConfigOverlayStaged reconciles a conflicting profile blob too.
        QJsonObject overlay = settings.defaultConfigJson();
        overlay.insert(QStringLiteral("Placement"),
                       QJsonObject{{QStringLiteral("EnabledModes"), QJsonObject{{QStringLiteral("autotile"), false}}}});
        overlay.insert(QStringLiteral("Tiling"), QJsonObject{{QStringLiteral("Enabled"), true}});
        modeSpy.clear();
        QVERIFY(settings.applyConfigOverlayStaged(overlay));
        QCOMPARE(settings.autotileEnabled(), false);
        QCOMPARE(settings.isModeEnabled(QString(PhosphorLayout::ModeId::Autotile)), false);
        QCOMPARE(modeSpy.count(), 1);
        QCOMPARE(modeSpy.at(0).at(0).toString(), QString(PhosphorLayout::ModeId::Autotile));
        QCOMPARE(modeSpy.at(0).at(1).toBool(), false);
    }

    void scrollingWidthKind_reseedsValueLikeMonolithicSettings()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString configPath = dir.filePath(QStringLiteral("scrollkind/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        std::unique_ptr<PhosphorConfig::IBackend> backend = createConfigBackend(configPath);
        ScrollingSettings scrolling(backend.get());

        // Start in Proportion (0.5). Switching to Fixed must re-seed to FixedPx with one settingsChanged().
        QSignalSpy kindSpy(&scrolling, &ScrollingSettings::scrollingDefaultColumnWidthKindChanged);
        QSignalSpy valSpy(&scrolling, &ScrollingSettings::scrollingDefaultColumnWidthValueChanged);
        QSignalSpy aggSpy(&scrolling, &ScrollingSettings::settingsChanged);

        scrolling.setScrollingDefaultColumnWidthKind(ConfigDefaults::scrollingWidthKindFixed());
        QCOMPARE(kindSpy.count(), 1);
        QCOMPARE(valSpy.count(), 1);
        QCOMPARE(aggSpy.count(), 1);
        QVERIFY(qFuzzyCompare(scrolling.scrollingDefaultColumnWidthValue(),
                              ConfigDefaults::scrollingDefaultColumnWidthFixedPx()));

        // Switching back to Proportion must re-seed to Proportion default with one settingsChanged().
        kindSpy.clear();
        valSpy.clear();
        aggSpy.clear();
        scrolling.setScrollingDefaultColumnWidthKind(ConfigDefaults::scrollingWidthKindProportion());
        QCOMPARE(kindSpy.count(), 1);
        QCOMPARE(valSpy.count(), 1);
        QCOMPARE(aggSpy.count(), 1);
        QVERIFY(qFuzzyCompare(scrolling.scrollingDefaultColumnWidthValue(),
                              ConfigDefaults::scrollingDefaultColumnWidthValue()));
    }

    void snapshotOrdering_reentrantSyncAndNonPropertyWriteValue()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString configPath = dir.filePath(QStringLiteral("snapshot/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        std::unique_ptr<PhosphorConfig::IBackend> backend = createConfigBackend(configPath);
        PlacementCoreSettings core(backend.get());
        PlacementCoreSettings sibling(backend.get());

        // Synchronous syncFromBackend inside a NOTIFY listener must not double-emit.
        int innerGapEmits = 0;
        const QMetaObject::Connection reentrantConn =
            connect(&core, &PlacementCoreSettings::innerGapChanged, this, [&] {
                ++innerGapEmits;
                core.syncFromBackend();
            });
        core.setInnerGap(25);
        QCOMPARE(innerGapEmits, 1);
        disconnect(reentrantConn);

        // Editing a different property on sibling must NOT be swallowed by a write on core.
        QSignalSpy outerSpy(&core, &PlacementCoreSettings::outerGapChanged);
        sibling.setOuterGap(30);
        core.setInnerGap(26);
        QCOMPARE(outerSpy.count(), 0);
        core.syncFromBackend();
        QCOMPARE(outerSpy.count(), 1);

        // writeValue / resetKey on a non-property schema key emits settingsChanged().
        QSignalSpy aggSpy(&core, &PlacementCoreSettings::settingsChanged);
        const int defaultFrameRate =
            core.readValue(ConfigDefaults::shadersGroup(), ConfigDefaults::frameRateKey()).toInt();
        core.writeValue(ConfigDefaults::shadersGroup(), ConfigDefaults::frameRateKey(), defaultFrameRate + 15);
        QCOMPARE(aggSpy.count(), 1);
        aggSpy.clear();
        core.resetKey(ConfigDefaults::shadersGroup(), ConfigDefaults::frameRateKey());
        QCOMPARE(aggSpy.count(), 1);
    }

    void monolithicSettings_composesWithFacadesAndSyncsBidirectionally()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString configPath = dir.filePath(QStringLiteral("compat/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        QTest::failOnWarning();
        std::unique_ptr<PhosphorConfig::IBackend> backend = createConfigBackend(configPath);
        Settings settings(backend.get(), nullptr, nullptr, nullptr);

        QCOMPARE(settings.configBackend(), backend.get());
        QVERIFY(settings.coreSettings() != nullptr);
        QVERIFY(settings.snappingSettings() != nullptr);
        QVERIFY(settings.tilingSettings() != nullptr);
        QVERIFY(settings.scrollingSettings() != nullptr);

        // Facade -> Settings signal sync.
        QSignalSpy settingsInnerSpy(&settings, &Settings::innerGapChanged);
        settings.coreSettings()->setInnerGap(14);
        QCOMPARE(settings.innerGap(), 14);
        QCOMPARE(settingsInnerSpy.count(), 1);

        // Settings -> Facade signal sync.
        QSignalSpy coreOuterSpy(settings.coreSettings(), &PlacementCoreSettings::outerGapChanged);
        settings.setOuterGap(20);
        QCOMPARE(settings.coreSettings()->outerGap(), 20);
        QCOMPARE(coreOuterSpy.count(), 1);

        settings.snappingSettings()->setZoneSpanEnabled(true);
        QCOMPARE(settings.zoneSpanEnabled(), true);
        settings.tilingSettings()->setAutotileMasterCount(4);
        QCOMPARE(settings.autotileMasterCount(), 4);
        settings.scrollingSettings()->setScrollingCropStraddlers(true);
        QCOMPARE(settings.scrollingCropStraddlers(), true);

        // Settings::setModeEnabled syncs legacy key, owned facades, and survives Settings::save() (not purged!).
        QSignalSpy snappingSpy(&settings, &Settings::snappingEnabledChanged);
        QSignalSpy facadeSnapSpy(settings.snappingSettings(), &SnappingSettings::snappingEnabledChanged);
        settings.setModeEnabled(QString(PhosphorLayout::ModeId::Snapping), false);
        QCOMPARE(snappingSpy.count(), 1);
        QCOMPARE(facadeSnapSpy.count(), 1);
        QCOMPARE(settings.snappingEnabled(), false);
        QCOMPARE(settings.isModeEnabled(QString(PhosphorLayout::ModeId::Snapping)), false);

        settings.setModeEnabled(QStringLiteral("monocle"), false);
        QVERIFY(settings.save());

        // Reload in a fresh Settings instance and verify all values survived purgeStaleKeys().
        std::unique_ptr<PhosphorConfig::IBackend> freshBackend = createConfigBackend(configPath);
        Settings reloaded(freshBackend.get(), nullptr, nullptr, nullptr);
        QCOMPARE(reloaded.innerGap(), 14);
        QCOMPARE(reloaded.outerGap(), 20);
        QCOMPARE(reloaded.zoneSpanEnabled(), true);
        QCOMPARE(reloaded.autotileMasterCount(), 4);
        QCOMPARE(reloaded.scrollingCropStraddlers(), true);
        QCOMPARE(reloaded.snappingEnabled(), false);
        QCOMPARE(reloaded.isModeEnabled(QString(PhosphorLayout::ModeId::Snapping)), false);
        QCOMPARE(reloaded.isModeEnabled(QStringLiteral("monocle")), false);

        // Reset clears Placement.EnabledModes as well and syncs owned facades.
        QSignalSpy resetCoreSpy(reloaded.coreSettings(), &PlacementCoreSettings::enabledModesChanged);
        reloaded.reset();
        QCOMPARE(resetCoreSpy.count(), 1);
        QVERIFY(reloaded.enabledModes().isEmpty());
        QCOMPARE(reloaded.isModeEnabled(QString(PhosphorLayout::ModeId::Snapping)), true);
        QCOMPARE(reloaded.isModeEnabled(QStringLiteral("monocle")), true);
    }

    void enabledModes_overlayDoesNotLeakIntoPersistedWrites()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString configPath = dir.filePath(QStringLiteral("overlay/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        std::unique_ptr<PhosphorConfig::IBackend> backend = createConfigBackend(configPath);
        auto* json = dynamic_cast<PhosphorConfig::JsonBackend*>(backend.get());
        QVERIFY(json != nullptr);

        SnappingSettings snapping(backend.get());
        PlacementCoreSettings core(backend.get());

        // Lay a read-only overlay over Placement.EnabledModes containing an
        // overlay-only mode ("preview-mode") and snapping=false.
        json->setOverlay(QJsonObject{{QStringLiteral("Placement"),
                                      QJsonObject{{QStringLiteral("EnabledModes"),
                                                   QJsonObject{{QStringLiteral("snapping"), false},
                                                               {QStringLiteral("preview-mode"), false}}}}}});

        // Toggling snapping through SnappingSettings must inspect persisted
        // Placement.EnabledModes (which is absent), so the overlay entry is NOT
        // copied into the persisted document.
        snapping.setSnappingEnabled(false);
        QVERIFY(snapping.save());
        json->setOverlay({});
        const QJsonObject persisted = readJson(configPath);
        QVERIFY(!persisted.contains(QStringLiteral("Placement")));
        QCOMPARE(persisted.value(QStringLiteral("Snapping")).toObject().value(QStringLiteral("Enabled")).toBool(true),
                 false);

        // clearModeEnabled also clears persisted Snapping.Enabled cleanly while an overlay is set.
        json->setOverlay(QJsonObject{{QStringLiteral("Snapping"), QJsonObject{{QStringLiteral("Enabled"), false}}}});
        core.clearModeEnabled(QString(PhosphorLayout::ModeId::Snapping));
        QVERIFY(core.save());
        json->setOverlay({});
        QCOMPARE(snapping.snappingEnabled(), true);
        QVERIFY(!readJson(configPath).value(QStringLiteral("Snapping")).toObject().contains(QStringLiteral("Enabled")));

        // core.setModeEnabled under Placement.EnabledModes overlay must not leak overlay entries into persisted state.
        // JsonBackend deep-merges object keys, so writing an unmasked key ("monocle") updates effective state while
        // writing a masked key ("snapping") leaves effective state unchanged and emits only settingsChanged().
        json->setOverlay(QJsonObject{{QStringLiteral("Placement"),
                                      QJsonObject{{QStringLiteral("EnabledModes"),
                                                   QJsonObject{{QStringLiteral("snapping"), false},
                                                               {QStringLiteral("preview-mode"), false}}}}}});
        core.syncFromBackend();
        QSignalSpy mapSpy(&core, &PlacementCoreSettings::enabledModesChanged);
        QSignalSpy modeSpy(&core, &PlacementCoreSettings::modeEnabledChanged);
        QSignalSpy aggSpy(&core, &PlacementCoreSettings::settingsChanged);

        core.setModeEnabled(QStringLiteral("monocle"), false);
        QCOMPARE(mapSpy.count(), 1);
        QCOMPARE(modeSpy.count(), 1);
        QCOMPARE(modeSpy.at(0).at(0).toString(), QStringLiteral("monocle"));
        QCOMPARE(modeSpy.at(0).at(1).toBool(), false);
        QCOMPARE(aggSpy.count(), 1);

        mapSpy.clear();
        modeSpy.clear();
        aggSpy.clear();
        core.setModeEnabled(QString(PhosphorLayout::ModeId::Snapping), false);
        QCOMPARE(mapSpy.count(), 0);
        QCOMPARE(modeSpy.count(), 0);
        QCOMPARE(aggSpy.count(), 1);
        QVERIFY(core.save());
        json->setOverlay({});
        const QJsonObject persistedUnderMapOverlay = readJson(configPath);
        const QJsonObject persistedUnderMapOverlayModes = persistedUnderMapOverlay.value(QStringLiteral("Placement"))
                                                              .toObject()
                                                              .value(QStringLiteral("EnabledModes"))
                                                              .toObject();
        QCOMPARE(persistedUnderMapOverlayModes.size(), 2);
        QCOMPARE(persistedUnderMapOverlayModes.value(QStringLiteral("monocle")).toBool(true), false);
        QCOMPARE(persistedUnderMapOverlayModes.value(QString(PhosphorLayout::ModeId::Snapping)).toBool(true), false);
        QVERIFY(!persistedUnderMapOverlayModes.contains(QStringLiteral("preview-mode")));
        QCOMPARE(persistedUnderMapOverlay.value(QStringLiteral("Snapping"))
                     .toObject()
                     .value(QStringLiteral("Enabled"))
                     .toBool(true),
                 false);

        // core.clearModeEnabled under Placement.EnabledModes overlay must clear only persisted entries and never
        // persist overlay-only entries.
        json->setOverlay(QJsonObject{{QStringLiteral("Placement"),
                                      QJsonObject{{QStringLiteral("EnabledModes"),
                                                   QJsonObject{{QStringLiteral("snapping"), false},
                                                               {QStringLiteral("preview-mode"), false}}}}}});
        core.syncFromBackend();
        mapSpy.clear();
        modeSpy.clear();
        aggSpy.clear();

        // Clearing the masked persisted "snapping" entry updates persisted storage without changing effective state.
        core.clearModeEnabled(QString(PhosphorLayout::ModeId::Snapping));
        QCOMPARE(mapSpy.count(), 0);
        QCOMPARE(modeSpy.count(), 0);
        QCOMPARE(aggSpy.count(), 1);

        // Clearing an overlay-only key is a persisted no-op and leaks nothing.
        mapSpy.clear();
        modeSpy.clear();
        aggSpy.clear();
        core.clearModeEnabled(QString(PhosphorLayout::ModeId::Snapping));
        QCOMPARE(mapSpy.count(), 0);
        QCOMPARE(modeSpy.count(), 0);
        QCOMPARE(aggSpy.count(), 0);

        // Clearing the unmasked persisted "monocle" entry updates effective state without writing "preview-mode".
        core.clearModeEnabled(QStringLiteral("monocle"));
        QCOMPARE(mapSpy.count(), 1);
        QCOMPARE(modeSpy.count(), 1);
        QCOMPARE(modeSpy.at(0).at(0).toString(), QStringLiteral("monocle"));
        QCOMPARE(modeSpy.at(0).at(1).toBool(), true);
        QCOMPARE(aggSpy.count(), 1);
        QVERIFY(core.save());
        json->setOverlay({});
        QVERIFY(!readJson(configPath).contains(QStringLiteral("Placement")));
        QVERIFY(!readJson(configPath).value(QStringLiteral("Snapping")).toObject().contains(QStringLiteral("Enabled")));

        // core.setModeEnabled under Snapping.Enabled overlay must still write persisted state even when the overlay
        // already matches the requested value, emitting enabledModesChanged + settingsChanged (not modeEnabledChanged).
        json->setOverlay(QJsonObject{{QStringLiteral("Snapping"), QJsonObject{{QStringLiteral("Enabled"), false}}}});
        core.syncFromBackend();
        mapSpy.clear();
        modeSpy.clear();
        aggSpy.clear();

        core.setModeEnabled(QString(PhosphorLayout::ModeId::Snapping), false);
        QCOMPARE(mapSpy.count(), 1);
        QCOMPARE(modeSpy.count(), 0);
        QCOMPARE(aggSpy.count(), 1);
        QVERIFY(core.save());
        json->setOverlay({});
        const QJsonObject persistedSnap = readJson(configPath);
        QCOMPARE(persistedSnap.value(QStringLiteral("Placement"))
                     .toObject()
                     .value(QStringLiteral("EnabledModes"))
                     .toObject()
                     .value(QStringLiteral("snapping"))
                     .toBool(true),
                 false);
        QCOMPARE(
            persistedSnap.value(QStringLiteral("Snapping")).toObject().value(QStringLiteral("Enabled")).toBool(true),
            false);

        // core.clearModeEnabled under Snapping.Enabled overlay clears both persisted map and persisted legacy key
        // while keeping effective modeEnabledChanged quiet under the overlay.
        json->setOverlay(QJsonObject{{QStringLiteral("Snapping"), QJsonObject{{QStringLiteral("Enabled"), false}}}});
        core.syncFromBackend();
        mapSpy.clear();
        modeSpy.clear();
        aggSpy.clear();

        core.clearModeEnabled(QString(PhosphorLayout::ModeId::Snapping));
        QCOMPARE(mapSpy.count(), 1);
        QCOMPARE(modeSpy.count(), 0);
        QCOMPARE(aggSpy.count(), 1);
        QVERIFY(core.save());
        json->setOverlay({});
        QVERIFY(!readJson(configPath).contains(QStringLiteral("Placement")));
        QVERIFY(!readJson(configPath).value(QStringLiteral("Snapping")).toObject().contains(QStringLiteral("Enabled")));
    }

    void placementCoreWriteValueAndResetKey_mirrorLegacyModeSwitches()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString configPath = dir.filePath(QStringLiteral("mirror/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        std::unique_ptr<PhosphorConfig::IBackend> backend = createConfigBackend(configPath);
        PlacementCoreSettings core(backend.get());
        SnappingSettings snapping(backend.get());
        TilingSettings tiling(backend.get());

        // writeValue on Placement.EnabledModes mirrors built-in entries to legacy switches.
        core.writeValue(ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey(),
                        QVariantMap{{QString(PhosphorLayout::ModeId::Snapping), false},
                                    {QString(PhosphorLayout::ModeId::Autotile), false}});
        QCOMPARE(snapping.snappingEnabled(), false);
        QCOMPARE(tiling.autotileEnabled(), false);
        QVERIFY(core.save());
        QCOMPARE(readJson(configPath)
                     .value(QStringLiteral("Snapping"))
                     .toObject()
                     .value(QStringLiteral("Enabled"))
                     .toBool(true),
                 false);
        QCOMPARE(readJson(configPath)
                     .value(QStringLiteral("Tiling"))
                     .toObject()
                     .value(QStringLiteral("Enabled"))
                     .toBool(true),
                 false);

        // Overwriting Placement.EnabledModes clears removed built-in legacy switches.
        core.writeValue(ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey(),
                        QVariantMap{{QString(PhosphorLayout::ModeId::Autotile), false}});
        QCOMPARE(snapping.snappingEnabled(), true);
        QCOMPARE(tiling.autotileEnabled(), false);

        // resetKey on Placement.EnabledModes clears remaining built-in legacy switches.
        core.resetKey(ConfigDefaults::placementGroup(), ConfigDefaults::enabledModesKey());
        QCOMPARE(snapping.snappingEnabled(), true);
        QCOMPARE(tiling.autotileEnabled(), true);
        QVERIFY(core.save());
        QVERIFY(!readJson(configPath).contains(QStringLiteral("Placement")));
        QVERIFY(!readJson(configPath).value(QStringLiteral("Snapping")).toObject().contains(QStringLiteral("Enabled")));
        QVERIFY(!readJson(configPath).value(QStringLiteral("Tiling")).toObject().contains(QStringLiteral("Enabled")));
    }

    void monolithicSettings_previewAndWrongEntryPolish()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString configPath = dir.filePath(QStringLiteral("polish/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        // Malformed Snapping.Enabled entry: setting Snapping.Enabled to its kept default clears the malformed entry
        // without emitting spurious signals.
        QJsonObject malformed;
        malformed.insert(QStringLiteral("_version"), PhosphorEngineRuntime::configSchemaVersion());
        malformed.insert(QStringLiteral("Snapping"), QJsonObject{{QStringLiteral("Enabled"), QStringLiteral("bogus")}});
        QVERIFY(writeJson(configPath, malformed));

        std::unique_ptr<PhosphorConfig::IBackend> backend = createConfigBackend(configPath);
        Settings settings(backend.get(), nullptr, nullptr, nullptr);
        QCOMPARE(settings.snappingEnabled(), true);
        QVERIFY(!settings.wrongFileEntries(readJson(configPath)).isEmpty());

        QSignalSpy snapSpy(&settings, &Settings::snappingEnabledChanged);
        QSignalSpy modeSpy(&settings, &Settings::modeEnabledChanged);
        QSignalSpy aggSpy(&settings, &Settings::settingsChanged);
        settings.setSnappingEnabled(true);
        QCOMPARE(snapSpy.count(), 0);
        QCOMPARE(modeSpy.count(), 0);
        QCOMPARE(aggSpy.count(), 0);
        QVERIFY(settings.save());
        QVERIFY(settings.wrongFileEntries(readJson(configPath)).isEmpty());

        // setValue on Placement.EnabledModes / Snapping.Enabled ends an active preview before writing.
        QVERIFY(settings.preview([&settings] {
            settings.setInnerGap(42);
            return true;
        }));
        QVERIFY(settings.hasPreview());
        QCOMPARE(settings.innerGap(), 42);
        QVERIFY(settings.setValue(ConfigDefaults::snappingGroup(), ConfigDefaults::enabledKey(), false));
        QVERIFY(!settings.hasPreview());
        QCOMPARE(settings.innerGap(), ConfigDefaults::innerGap());
        QCOMPARE(settings.snappingEnabled(), false);

        // Owned-facade write during an active preview ends preview in one unified diff and syncs source.
        PlacementCoreSettings* core = settings.coreSettings();
        QVERIFY(core != nullptr);
        QVERIFY(settings.preview([&settings] {
            settings.setInnerGap(44);
            return true;
        }));
        QVERIFY(settings.hasPreview());
        QCOMPARE(core->innerGap(), 44);
        QSignalSpy coreInnerSpy(core, &PlacementCoreSettings::innerGapChanged);
        QSignalSpy settingsInnerSpy(&settings, &Settings::innerGapChanged);
        QSignalSpy settingsOuterSpy(&settings, &Settings::outerGapChanged);
        core->setOuterGap(30);
        QVERIFY(!settings.hasPreview());
        QCOMPARE(settings.innerGap(), ConfigDefaults::innerGap());
        QCOMPARE(core->innerGap(), ConfigDefaults::innerGap());
        QCOMPARE(settings.outerGap(), 30);
        QCOMPARE(coreInnerSpy.count(), 1);
        QCOMPARE(settingsInnerSpy.count(), 1);
        QCOMPARE(settingsOuterSpy.count(), 1);
    }
};

QTEST_MAIN(TestSettingsFacades)
#include "test_settings_facades.moc"
