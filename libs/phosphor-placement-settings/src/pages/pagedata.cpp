// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "pagedata.h"
#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>

namespace PhosphorPlacementSettings {

namespace {

using Entries = QList<PhosphorControl::ConfigEntry>;

// The shared cards of the Snapping pages. Each card is one QML component that
// two pages host (SnappingZoneSpanCard.qml, SnappingWindowHandlingCard.qml and
// SnappingFocusCard.qml), so the entries of a card are written once here and
// each page that hosts the card adds them.

Entries snappingZoneSpanCardEntries()
{
    using CD = ConfigDefaults;
    const QString group = CD::snappingBehaviorZoneSpanGroup();
    const QString card = QStringLiteral("zoneSpan");
    return {
        // The toggle of the card is this setting, so its anchor is the anchor
        // of the card.
        {card, group, CD::enabledKey(), card},
        // The list is bound through the triggers part (SnappingTriggers).
        {QStringLiteral("spanModifier"), group, CD::triggersKey(), card},
        {QStringLiteral("zoneSpanToggleMode"), group, CD::toggleActivationKey(), card},
        {QStringLiteral("zoneSpanReleaseGracePeriod"), group, CD::releaseGraceMsKey(), card},
        {QStringLiteral("edgeThreshold"), CD::snappingGapsGroup(), CD::adjacentThresholdKey(), card},
    };
}

Entries snappingWindowHandlingCardEntries()
{
    using CD = ConfigDefaults;
    const QString group = CD::snappingBehaviorWindowHandlingGroup();
    const QString card = QStringLiteral("windowHandling");
    return {
        {QStringLiteral("reSnapOnResolutionChange"), group, CD::keepOnResolutionChangeKey(), card},
        {QStringLiteral("openNewWindowsInLastUsedZone"), group, CD::moveNewToLastZoneKey(), card},
        {QStringLiteral("autoAssignNewWindowsAllLayouts"), group, CD::autoAssignAllLayoutsKey(), card},
        {QStringLiteral("snappingOverflowBehavior"), group, CD::overflowBehaviorKey(), card},
        {QStringLiteral("snappingOverflowFollowWindow"), group, CD::overflowFollowWindowKey(), card},
        {QStringLiteral("restoreSizeOnUnsnap"), group, CD::restoreOnUnsnapKey(), card},
        {QStringLiteral("restoreWindowsToPreviousZone"), group, CD::restoreOnLoginKey(), card},
        {QStringLiteral("restoreUnsnappedWindowsPosition"), group, CD::restoreFloatedOnLoginKey(), card},
        {QStringLiteral("keepFloatingAbove"), group, CD::keepFloatingAboveKey(), card},
        {QStringLiteral("unfloatToZoneFallback"), group, CD::unfloatFallbackToZoneKey(), card},
        {QStringLiteral("stickyWindows"), group, CD::stickyWindowHandlingKey(), card},
    };
}

Entries snappingFocusCardEntries()
{
    using CD = ConfigDefaults;
    const QString card = QStringLiteral("focus");
    return {
        {QStringLiteral("focusNewWindows"), CD::snappingBehaviorGroup(), CD::focusNewWindowsKey(), card},
        {QStringLiteral("focusFollowsMouse"), CD::snappingBehaviorGroup(), CD::focusFollowsMouseKey(), card},
    };
}

// The shared cards of the Tiling pages (TilingWindowHandlingCard.qml and
// TilingFocusCard.qml), which Tiling > Window and the simple Tiling page host.

Entries tilingWindowHandlingCardEntries()
{
    using CD = ConfigDefaults;
    const QString group = CD::tilingBehaviorGroup();
    const QString card = QStringLiteral("windowHandling");
    return {
        {QStringLiteral("newWindowPlacement"), group, CD::insertPositionKey(), card},
        {QStringLiteral("respectMinimumSize"), group, CD::respectMinimumSizeKey(), card},
        // Smart gaps is per mode, so tiling keeps its own key under Tiling.Gaps.
        {QStringLiteral("smartGaps"), CD::tilingGapsGroup(), CD::smartGapsKey(), card},
        {QStringLiteral("restoreUntiledWindowsPosition"), group, CD::restoreFloatedOnLoginKey(), card},
        {QStringLiteral("keepFloatingAbove"), group, CD::keepFloatingAboveKey(), card},
        {QStringLiteral("stickyWindows"), group, CD::stickyWindowHandlingKey(), card},
        {QStringLiteral("dragBehavior"), group, CD::dragBehaviorKey(), card},
        {QStringLiteral("overflowBehavior"), group, CD::overflowBehaviorKey(), card},
        {QStringLiteral("overflowFollowWindow"), group, CD::overflowFollowWindowKey(), card},
    };
}

// The rows of the algorithm that Tiling > Algorithm and the simple Tiling page
// both show, in @p section: the picker, the master ratio, the max windows,
// and the master count. Tiling > Algorithm owns the keys. Each page shows the
// tuning of the selected algorithm from the `tuning` part, and the global key
// is the value before the algorithm has a slot. The writes of the tuning go
// to the slot of the algorithm through the setters of the part.
Entries tilingAlgorithmRowEntries(const QString& section)
{
    using CD = ConfigDefaults;
    const QString group = CD::tilingAlgorithmGroup();
    return {
        {QStringLiteral("defaultAlgorithm"), group, CD::defaultKey(), section},
        {QStringLiteral("masterRatio"), group, CD::splitRatioKey(), section},
        {QStringLiteral("maxWindows"), group, CD::maxWindowsKey(), section},
        {QStringLiteral("masterCount"), group, CD::masterCountKey(), section},
    };
}

Entries tilingFocusCardEntries()
{
    using CD = ConfigDefaults;
    const QString card = QStringLiteral("focus");
    return {
        {QStringLiteral("focusNewWindows"), CD::tilingBehaviorGroup(), CD::focusNewWindowsKey(), card},
        {QStringLiteral("focusFollowsMouse"), CD::tilingBehaviorGroup(), CD::focusFollowsMouseKey(), card},
    };
}

Entries scrollingWindowHandlingCardEntries()
{
    using CD = ConfigDefaults;
    const QString group = CD::scrollingBehaviorGroup();
    const QString card = QStringLiteral("scrollingWindowHandling");
    return {
        {QStringLiteral("scrollingNewWindowPlacement"), group, CD::insertPositionKey(), card},
        {QStringLiteral("scrollingGroupSameAppAsTabs"), group, CD::groupSameAppAsTabsKey(), card},
        {QStringLiteral("scrollingSmartGaps"), group, CD::smartGapsKey(), card},
        {QStringLiteral("scrollingRespectMinimumSize"), group, CD::respectMinimumSizeKey(), card},
        {QStringLiteral("scrollingCenterShortColumns"), group, CD::centerShortColumnsKey(), card},
        {QStringLiteral("scrollingRestoreStripsOnLogin"), group, CD::restoreOnLoginKey(), card},
        {QStringLiteral("scrollingRestoreFloatedOnLogin"), group, CD::restoreFloatedOnLoginKey(), card},
        {QStringLiteral("scrollingKeepFloatingAbove"), group, CD::keepFloatingAboveKey(), card},
        {QStringLiteral("scrollingStickyWindows"), group, CD::stickyWindowHandlingKey(), card},
        {QStringLiteral("scrollingColumnWidthStep"), group, CD::columnWidthStepPercentKey(), card},
        {QStringLiteral("scrollingWindowHeightStep"), group, CD::windowHeightStepPercentKey(), card},
        {QStringLiteral("scrollingViewScrollStep"), group, CD::viewScrollStepPercentKey(), card},
    };
}

Entries scrollingFocusCardEntries()
{
    using CD = ConfigDefaults;
    const QString card = QStringLiteral("scrollingFocus");
    return {
        {QStringLiteral("centerFocusedColumn"), CD::scrollingGroup(), CD::centerFocusedColumnKey(), card},
        {QStringLiteral("alwaysCenterSingleColumn"), CD::scrollingGroup(), CD::alwaysCenterSingleColumnKey(), card},
        {QStringLiteral("cropStraddlers"), CD::scrollingGroup(), CD::cropStraddlersKey(), card},
        {QStringLiteral("scrollingFocusNewWindows"), CD::scrollingBehaviorGroup(), CD::focusNewWindowsKey(), card},
        {QStringLiteral("scrollingFocusFollowsMouse"), CD::scrollingBehaviorGroup(), CD::focusFollowsMouseKey(), card},
        {QStringLiteral("scrollingFocusFollowsMouseMaxScroll"), CD::scrollingBehaviorGroup(),
         CD::focusFollowsMouseMaxScrollKey(), card},
        {QStringLiteral("wheelFocusEnabled"), CD::scrollingGroup(), CD::wheelFocusEnabledKey(), card},
        // The two lists are bound through the triggers part (ScrollingTriggers).
        {QStringLiteral("wheelFocusTriggers"), CD::scrollingWheelFocusGroup(), CD::triggersKey(), card},
        {QStringLiteral("wheelViewTriggers"), CD::scrollingWheelViewGroup(), CD::triggersKey(), card},
        {QStringLiteral("wheelFocusInverted"), CD::scrollingGroup(), CD::wheelFocusInvertedKey(), card},
    };
}

// The shared entries of the two drag selector pages
// (SnappingZoneSelectorPage.qml and ScrollingZoneSelectorPage.qml), over the
// selector group of each page. Both groups use the same keys.

Entries zoneSelectorCardEntries(const QString& group)
{
    using CD = ConfigDefaults;
    const QString position = QStringLiteral("positionTrigger");
    const QString size = QStringLiteral("previewSize");
    return {
        {QStringLiteral("popupPosition"), group, CD::positionKey(), position},
        {QStringLiteral("triggerDistance"), group, CD::triggerDistanceKey(), position},
        {QStringLiteral("previewSizeMode"), group, CD::sizeModeKey(), size},
        {QStringLiteral("previewWidth"), group, CD::previewWidthKey(), size},
        {QStringLiteral("previewHeight"), group, CD::previewHeightKey(), size},
        // No row shows this key (it is set over D-Bus or by hand), but it is
        // in the group of the page, so Reset and Discard cover it.
        {QStringLiteral("previewLockAspect"), group, CD::previewLockAspectKey()},
    };
}

// The Strip direction card (ScrollingStripDirectionCard.qml), hosted by
// Scrolling > Window and the simple Scrolling page. The card reads the
// override of the screen in scope before the global value.
Entries scrollingStripDirectionCardEntries()
{
    using CD = ConfigDefaults;
    return {
        {QStringLiteral("stripAxis"), CD::scrollingGroup(), CD::stripAxisKey(), QStringLiteral("stripDirection")},
    };
}

} // namespace

const QList<PhosphorControl::ConfigEntry>& editorPageEntries()
{
    using CD = ConfigDefaults;
    static const QList<PhosphorControl::ConfigEntry> entries = [] {
        const QString shortcuts = QStringLiteral("editorShortcuts");
        const QString snapping = QStringLiteral("editorSnapping");
        const QString fillOnDrop = QStringLiteral("editorFillOnDrop");
        const QString appearance = QStringLiteral("editorAppearance");
        return QList<PhosphorControl::ConfigEntry>{
            {QStringLiteral("editorDuplicateShortcut"), CD::editorShortcutsGroup(), CD::duplicateKey(), shortcuts},
            {QStringLiteral("editorSplitHorizontalShortcut"), CD::editorShortcutsGroup(), CD::splitHorizontalKey(),
             shortcuts},
            {QStringLiteral("editorSplitVerticalShortcut"), CD::editorShortcutsGroup(), CD::splitVerticalKey(),
             shortcuts},
            {QStringLiteral("editorFillShortcut"), CD::editorShortcutsGroup(), CD::fillKey(), shortcuts},
            {QStringLiteral("editorGridSnapping"), CD::editorSnappingGroup(), CD::gridEnabledKey(), snapping},
            {QStringLiteral("editorEdgeSnapping"), CD::editorSnappingGroup(), CD::edgeEnabledKey(), snapping},
            {QStringLiteral("editorSnapIntervalX"), CD::editorSnappingGroup(), CD::intervalXKey(), snapping},
            {QStringLiteral("editorSnapIntervalY"), CD::editorSnappingGroup(), CD::intervalYKey(), snapping},
            {QStringLiteral("editorSnapOverrideModifier"), CD::editorSnappingGroup(), CD::overrideModifierKey(),
             snapping},
            // The toggle of the Fill on Drop card is this setting, so its anchor
            // is the anchor of the card.
            {fillOnDrop, CD::editorFillOnDropGroup(), CD::enabledKey(), fillOnDrop},
            {QStringLiteral("editorFillOnDropModifier"), CD::editorFillOnDropGroup(), CD::modifierKey(), fillOnDrop},
            {QStringLiteral("editorBackgroundOpacity"), CD::editorBackgroundGroup(), CD::opacityKey(), appearance},
        };
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& scrollingTabsPageEntries()
{
    using CD = ConfigDefaults;
    static const QList<PhosphorControl::ConfigEntry> entries = [] {
        const QString group = CD::scrollingTabIndicatorGroup();
        const QString indicator = QStringLiteral("tabIndicator");
        const QString sizing = QStringLiteral("tabIndicatorSizing");
        const QString colors = QStringLiteral("tabIndicatorColors");
        return QList<PhosphorControl::ConfigEntry>{
            {QStringLiteral("tabIndicatorEnabled"), group, CD::enabledKey(), indicator},
            {QStringLiteral("tabIndicatorStyle"), group, CD::styleKey(), indicator},
            {QStringLiteral("tabIndicatorPosition"), group, CD::positionKey(), indicator},
            {QStringLiteral("tabIndicatorHideWhenSingleTab"), group, CD::hideWhenSingleTabKey(), indicator},
            {QStringLiteral("tabIndicatorPlaceWithinColumn"), group, CD::placeWithinColumnKey(), sizing},
            {QStringLiteral("tabIndicatorGap"), group, CD::gapKey(), sizing},
            {QStringLiteral("tabIndicatorWidth"), group, CD::widthKey(), sizing},
            {QStringLiteral("tabIndicatorLength"), group, CD::lengthProportionKey(), sizing},
            {QStringLiteral("tabIndicatorGapsBetweenTabs"), group, CD::gapsBetweenTabsKey(), sizing},
            // The "Fully rounded tabs" switch and the "Corner radius" spin box
            // both write this key. The floor of its range is the pill.
            {QStringLiteral("tabIndicatorCornerRadius"), group, CD::cornerRadiusKey(), sizing},
            // The five keys of the Font row (anchor "tabIndicatorFont").
            {QStringLiteral("tabIndicatorFontFamily"), group, CD::fontFamilyKey(), indicator},
            {QStringLiteral("tabIndicatorFontWeight"), group, CD::fontWeightKey(), indicator},
            {QStringLiteral("tabIndicatorFontItalic"), group, CD::fontItalicKey(), indicator},
            {QStringLiteral("tabIndicatorFontUnderline"), group, CD::fontUnderlineKey(), indicator},
            {QStringLiteral("tabIndicatorFontStrikeout"), group, CD::fontStrikeoutKey(), indicator},
            {QStringLiteral("tabIndicatorActiveColor"), group, CD::activeColorKey(), colors},
            {QStringLiteral("tabIndicatorInactiveColor"), group, CD::inactiveColorKey(), colors},
            {QStringLiteral("tabIndicatorUrgentColor"), group, CD::urgentColorKey(), colors},
        };
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& overlaysAppearancePageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString colorsGroup = CD::snappingZonesColorsGroup();
        const QString labelsGroup = CD::snappingZonesLabelsGroup();
        const QString colors = QStringLiteral("colors");
        const QString opacity = QStringLiteral("opacity");
        const QString border = QStringLiteral("border");
        const QString labels = QStringLiteral("zoneLabels");
        const QString effects = QStringLiteral("effects");
        return Entries{
            {QStringLiteral("highlightColor"), colorsGroup, CD::highlightKey(), colors},
            {QStringLiteral("inactiveColor"), colorsGroup, CD::inactiveKey(), colors},
            {QStringLiteral("borderColor"), colorsGroup, CD::borderKey(), colors},
            {QStringLiteral("activeOpacity"), CD::snappingZonesOpacityGroup(), CD::activeKey(), opacity},
            {QStringLiteral("inactiveOpacity"), CD::snappingZonesOpacityGroup(), CD::inactiveKey(), opacity},
            {QStringLiteral("borderWidth"), CD::snappingZonesBorderGroup(), CD::widthKey(), border},
            {QStringLiteral("borderRadius"), CD::snappingZonesBorderGroup(), CD::radiusKey(), border},
            {QStringLiteral("labelColor"), labelsGroup, CD::fontColorKey(), labels},
            // The five keys of the Font row (anchor "font").
            {QStringLiteral("labelFontFamily"), labelsGroup, CD::fontFamilyKey(), labels},
            {QStringLiteral("labelFontWeight"), labelsGroup, CD::fontWeightKey(), labels},
            {QStringLiteral("labelFontItalic"), labelsGroup, CD::fontItalicKey(), labels},
            {QStringLiteral("labelFontUnderline"), labelsGroup, CD::fontUnderlineKey(), labels},
            {QStringLiteral("labelFontStrikeout"), labelsGroup, CD::fontStrikeoutKey(), labels},
            {QStringLiteral("labelScale"), labelsGroup, CD::fontSizeScaleKey(), labels},
            {QStringLiteral("zoneNumbers"), CD::snappingEffectsGroup(), CD::showNumbersKey(), effects},
            {QStringLiteral("flashOnLayoutSwitch"), CD::snappingEffectsGroup(), CD::flashOnSwitchKey(), effects},
        };
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& overlaysAssignmentsPageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries{
        {QStringLiteral("overlayShaderTree"), CD::overlaysGroup(), CD::overlayShaderTreeKey()},
    };
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& generalPageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString assignment = QStringLiteral("layoutAssignment");
        const QString osd = QStringLiteral("onScreenDisplay");
        const QString filtering = QStringLiteral("windowFiltering");
        const QString effects = CD::snappingEffectsGroup();
        return Entries{
            {QStringLiteral("suppressDefaultLayoutAssignment"), CD::snappingBehaviorWindowHandlingGroup(),
             CD::suppressDefaultLayoutAssignmentKey(), assignment},
            {QStringLiteral("sessionOnlyLayoutSwitches"), CD::snappingBehaviorWindowHandlingGroup(),
             CD::sessionOnlyLayoutSwitchesKey(), assignment},
            {QStringLiteral("showOsd"), effects, CD::showOsdKey(), osd},
            {QStringLiteral("osdOnLayoutSwitch"), effects, CD::osdOnLayoutSwitchKey(), osd},
            {QStringLiteral("osdOnDesktopSwitch"), effects, CD::osdOnDesktopSwitchKey(), osd},
            {QStringLiteral("navigationOsd"), effects, CD::navigationOsdKey(), osd},
            {QStringLiteral("overlayDisplayMode"), effects, CD::overlayDisplayModeKey(), osd},
            {QStringLiteral("minimumWindowWidth"), CD::exclusionsGroup(), CD::minimumWindowWidthKey(), filtering},
            {QStringLiteral("minimumWindowHeight"), CD::exclusionsGroup(), CD::minimumWindowHeightKey(), filtering},
        };
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& shadersPageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString shaderEffects = QStringLiteral("shaderEffects");
        const QString spectrum = QStringLiteral("audioSpectrum");
        const QString analysis = QStringLiteral("audioAnalysis");
        const QString audio = CD::shadersAudioGroup();
        return Entries{
            {QStringLiteral("frameRate"), CD::shadersGroup(), CD::frameRateKey(), shaderEffects},
            {QStringLiteral("audioSpectrumEnabled"), audio, CD::enabledKey(), spectrum},
            {QStringLiteral("spectrumBars"), audio, CD::barsKey(), spectrum},
            {QStringLiteral("audioNoiseReduction"), audio, CD::noiseReductionKey(), analysis},
            {QStringLiteral("audioExtraSmoothing"), audio, CD::extraSmoothingKey(), analysis},
            {QStringLiteral("audioAutosens"), audio, CD::autosensKey(), analysis},
            {QStringLiteral("audioSensitivity"), audio, CD::sensitivityKey(), analysis},
            {QStringLiteral("audioLowerCutoff"), audio, CD::lowerCutoffHzKey(), analysis},
            {QStringLiteral("audioHigherCutoff"), audio, CD::higherCutoffHzKey(), analysis},
            {QStringLiteral("audioChannelMode"), audio, CD::channelModeKey(), analysis},
            {QStringLiteral("audioReverse"), audio, CD::reverseKey(), analysis},
            {QStringLiteral("audioMonstercat"), audio, CD::monstercatKey(), analysis},
            {QStringLiteral("audioWaves"), audio, CD::wavesKey(), analysis},
            {QStringLiteral("audioInputSource"), audio, CD::inputSourceKey(), analysis},
        };
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& workspacesPageEntries()
{
    static const Entries entries = [] {
        Entries out = workspacesBehaviorPageEntries();
        out.append(workspacesNamedPageEntries());
        return out;
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& workspacesBehaviorPageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString group = CD::workspacesBehaviorGroup();
        const QString behavior = QStringLiteral("workspacesBehavior");
        return Entries{
            // The sidebar toggle of the Workspaces row is the switch of the
            // feature, so the page has no row for it.
            {QStringLiteral("workspacesEnabled"), group, CD::enabledKey()},
            {QStringLiteral("workspacesSnapBackOsdHint"), group, CD::snapBackOsdHintKey(), behavior},
            {QStringLiteral("workspacesFullscreenOwnWorkspace"), group, CD::fullscreenOwnWorkspaceKey(), behavior},
            {QStringLiteral("workspacesBorderlessOwnWorkspace"), group, CD::borderlessOwnWorkspaceKey(), behavior},
            {QStringLiteral("workspacesMaximizedOwnWorkspace"), group, CD::maximizedOwnWorkspaceKey(), behavior},
        };
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& workspacesNamedPageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries{
        // The page edits a staged copy of the list and writes the whole list
        // through Settings::setWorkspacesNamedEntries, which keeps the ids
        // and the slot targets paired. The focus and move chords of each
        // entry are fields of its map, so this one key holds them too.
        {QStringLiteral("workspacesNamedList"), CD::workspacesNamedGroup(), CD::entriesKey()},
    };
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& workspacesShortcutsPageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString chords = CD::shortcutsGlobalGroup();
        const QString verbs = QStringLiteral("workspaceVerbShortcuts");
        const QString quick = QStringLiteral("workspaceQuickShortcuts");
        // The rows bind the chord properties of Settings by name, and a slot
        // target through Settings::setWorkspaceSlotTarget, which writes the id
        // and the name of the target together. The anchors name the keys.
        Entries out{
            {QStringLiteral("workspaceFocusUp"), chords, CD::workspaceFocusUpKey(), verbs},
            {QStringLiteral("workspaceFocusDown"), chords, CD::workspaceFocusDownKey(), verbs},
            {QStringLiteral("workspaceMoveWindowUp"), chords, CD::workspaceMoveWindowUpKey(), verbs},
            {QStringLiteral("workspaceMoveWindowDown"), chords, CD::workspaceMoveWindowDownKey(), verbs},
            {QStringLiteral("workspaceMoveColumnUp"), chords, CD::workspaceMoveColumnUpKey(), verbs},
            {QStringLiteral("workspaceMoveColumnDown"), chords, CD::workspaceMoveColumnDownKey(), verbs},
            {QStringLiteral("workspaceReorderUp"), chords, CD::workspaceReorderUpKey(), verbs},
            {QStringLiteral("workspaceReorderDown"), chords, CD::workspaceReorderDownKey(), verbs},
            {QStringLiteral("workspaceMoveToMonitorLeft"), chords, CD::workspaceMoveToMonitorLeftKey(), verbs},
            {QStringLiteral("workspaceMoveToMonitorRight"), chords, CD::workspaceMoveToMonitorRightKey(), verbs},
        };
        for (int slot = 1; slot <= CD::WorkspaceSlotCount; ++slot) {
            const QString n = QString::number(slot);
            out.append({QStringLiteral("workspaceFocusSlot") + n, chords, CD::workspaceFocusSlotKey(slot), quick});
            out.append({QStringLiteral("workspaceMoveSlot") + n, chords, CD::workspaceMoveSlotKey(slot), quick});
            out.append({QStringLiteral("workspaceSlotTargetId") + n, CD::workspacesSlotsGroup(),
                        CD::workspaceSlotTargetIdKey(slot), quick});
            out.append({QStringLiteral("workspaceSlotTarget") + n, CD::workspacesSlotsGroup(),
                        CD::workspaceSlotTargetKey(slot), quick});
        }
        return out;
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& snappingOverlayBehaviorPageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString group = CD::snappingBehaviorGroup();
        const QString triggers = QStringLiteral("triggers");
        const QString display = QStringLiteral("display");
        Entries out{
            // The enable switch of the mode. No row of the page shows it: the
            // sidebar toggle of Snapping writes it. The page owns it so that a
            // pending flip of the toggle takes part in the dirty mark and in
            // Discard. Per-page Reset leaves it alone
            // (resetExemptModeEnableKeys).
            {QStringLiteral("snappingEnabled"), CD::snappingGroup(), CD::enabledKey()},
            // The list is bound through the triggers part (SnappingTriggers).
            // Its AlwaysActive sentinel is the "Activate on every drag" switch.
            {QStringLiteral("holdToActivate"), group, CD::triggersKey(), triggers},
            {QStringLiteral("triggersToggleMode"), group, CD::toggleActivationKey(), triggers},
            {QStringLiteral("releaseGracePeriod"), group, CD::releaseGraceMsKey(), triggers},
        };
        out += snappingZoneSpanCardEntries();
        out += Entries{
            {QStringLiteral("showZonesOnAllMonitors"), CD::snappingBehaviorDisplayGroup(), CD::showOnAllMonitorsKey(),
             display},
            {QStringLiteral("filterByAspectRatio"), CD::snappingBehaviorDisplayGroup(), CD::filterByAspectRatioKey(),
             display},
        };
        return out;
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& snappingWindowBehaviorPageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString group = CD::snappingBehaviorSnapAssistGroup();
        const QString snapAssist = QStringLiteral("snapAssist");
        Entries out{
            // The toggle of the card is this setting, so its anchor is the
            // anchor of the card.
            {snapAssist, group, CD::featureEnabledKey(), snapAssist},
            {QStringLiteral("alwaysShowAfterSnapping"), group, CD::enabledKey(), snapAssist},
            // The list is bound through the triggers part (SnappingTriggers).
            {QStringLiteral("holdToEnable"), group, CD::triggersKey(), snapAssist},
            {QStringLiteral("snapAssistReleaseGracePeriod"), group, CD::releaseGraceMsKey(), snapAssist},
        };
        out += snappingWindowHandlingCardEntries();
        // The default snapping layout. No row of this page shows it: a layout
        // card on Snapping > Layouts sets it from its context menu. The
        // library page stages no config, so the key belongs to the page that
        // owns the rest of its group, and the context menu attributes the
        // write to this page. Per-page Reset leaves it alone
        // (resetExemptDefaultSelectionKeys).
        out += PhosphorControl::ConfigEntry{QStringLiteral("snappingDefaultLayout"),
                                            CD::snappingBehaviorWindowHandlingGroup(), CD::defaultLayoutIdKey()};
        out += snappingFocusCardEntries();
        return out;
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& snappingSimplePageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString card = QStringLiteral("snappingSimple");
        Entries out{
            // The list is bound through the triggers part (SnappingTriggers).
            // Its AlwaysActive sentinel is the "Show zones on every drag"
            // switch.
            {QStringLiteral("simpleHoldToActivate"), CD::snappingBehaviorGroup(), CD::triggersKey(), card},
            // No row of this page shows the toggle mode. The page reads it to
            // turn off the grace row, as the Overlay page does.
            {QStringLiteral("triggersToggleMode"), CD::snappingBehaviorGroup(), CD::toggleActivationKey(), card},
            {QStringLiteral("simpleReleaseGracePeriod"), CD::snappingBehaviorGroup(), CD::releaseGraceMsKey(), card},
            {QStringLiteral("simpleSnapAssist"), CD::snappingBehaviorSnapAssistGroup(), CD::featureEnabledKey(), card},
            {QStringLiteral("simpleAlwaysShowAfterSnapping"), CD::snappingBehaviorSnapAssistGroup(), CD::enabledKey(),
             card},
        };
        out += snappingZoneSpanCardEntries();
        out += snappingWindowHandlingCardEntries();
        out += snappingFocusCardEntries();
        return out;
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& tilingBehaviorPageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString group = CD::tilingBehaviorGroup();
        const QString triggers = QStringLiteral("triggers");
        Entries out{
            // The enable switch of the mode. No row of the page shows it: the
            // sidebar toggle of Tiling writes it. The page owns it so that a
            // pending flip of the toggle takes part in the dirty mark and in
            // Discard. Per-page Reset leaves it alone
            // (resetExemptModeEnableKeys).
            {QStringLiteral("tilingEnabled"), CD::tilingGroup(), CD::enabledKey()},
            // The list is bound through the triggers part (TilingTriggers).
            // Its AlwaysActive sentinel is the "Always re-insert on drag"
            // switch.
            {QStringLiteral("holdToReinsert"), group, CD::triggersKey(), triggers},
            {QStringLiteral("triggersToggleMode"), group, CD::toggleActivationKey(), triggers},
            {QStringLiteral("releaseGracePeriod"), group, CD::releaseGraceMsKey(), triggers},
        };
        out += tilingWindowHandlingCardEntries();
        out += tilingFocusCardEntries();
        return out;
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& tilingSimplePageEntries()
{
    static const Entries entries = tilingAlgorithmRowEntries(QStringLiteral("tilingSimple"))
        + tilingWindowHandlingCardEntries() + tilingFocusCardEntries();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& tilingAlgorithmPageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString group = CD::tilingAlgorithmGroup();
        const QString algorithm = QStringLiteral("algorithm");
        return tilingAlgorithmRowEntries(algorithm)
            + Entries{
                {QStringLiteral("ratioStepSize"), group, CD::splitRatioStepKey(), algorithm},
                {QStringLiteral("singleWindowShape"), group, CD::singleWindowAspectKey(), algorithm},
                // The tuning of every algorithm, in one map. The `tuning` part
                // reads and writes it, so it has no row. The page owns it for
                // its dirty mark, Reset and Discard.
                {QStringLiteral("perAlgorithmSettings"), group, CD::perAlgorithmSettingsKey()},
            };
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& scrollingColumnsPageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString group = CD::scrollingGroup();
        const QString newColumns = QStringLiteral("newColumns");
        const QString presets = QStringLiteral("scrollingPresets");
        return Entries{
            // The enable switch of the mode is in the sidebar. The page owns
            // its key.
            {QStringLiteral("scrollingEnabled"), group, CD::enabledKey()},
            {QStringLiteral("defaultColumnWidthKind"), group, CD::defaultColumnWidthKindKey(), newColumns},
            // The "Proportion of the strip" slider and the "Fixed width" spin
            // box both write this key. The kind tells which one is live.
            {QStringLiteral("defaultColumnWidthValue"), group, CD::defaultColumnWidthValueKey(), newColumns},
            {QStringLiteral("defaultColumnWidthPresetIndex"), group, CD::defaultColumnWidthPresetIndexKey(),
             newColumns},
            {QStringLiteral("defaultColumnDisplay"), group, CD::defaultColumnDisplayKey(), newColumns},
            {QStringLiteral("defaultWindowHeightKind"), group, CD::defaultWindowHeightKindKey(), newColumns},
            {QStringLiteral("defaultWindowHeightValue"), group, CD::defaultWindowHeightValueKey(), newColumns},
            {QStringLiteral("defaultWindowHeightPresetIndex"), group, CD::defaultWindowHeightPresetIndexKey(),
             newColumns},
            {QStringLiteral("presetColumnWidths"), group, CD::presetColumnWidthsKey(), presets},
            {QStringLiteral("presetWindowHeights"), group, CD::presetWindowHeightsKey(), presets},
            // No row edits the default template: the context menu of a
            // template card on Scrolling > Templates sets it. The page owns
            // the key for its dirty mark and Discard, and Reset leaves it out
            // (resetExemptDefaultSelectionKeys).
            {QStringLiteral("scrollingDefaultTemplate"), group, CD::defaultTemplateKey()},
        };
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& scrollingWindowPageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString triggers = QStringLiteral("scrollingTriggers");
        const QString dragScroll = QStringLiteral("scrollingDragScroll");
        const QString dropIndicator = QStringLiteral("scrollingDropIndicator");
        const QString behavior = CD::scrollingBehaviorGroup();
        const QString drop = CD::scrollingDropIndicatorGroup();
        Entries out{
            // The list is bound through the triggers part (ScrollingTriggers).
            // Its AlwaysActive sentinel is the "Always re-insert on drag"
            // switch.
            {QStringLiteral("scrollingHoldToReinsert"), behavior, CD::triggersKey(), triggers},
            {QStringLiteral("scrollingTriggersToggleMode"), behavior, CD::toggleActivationKey(), triggers},
            {QStringLiteral("scrollingReleaseGracePeriod"), behavior, CD::releaseGraceMsKey(), triggers},
            {QStringLiteral("scrollingDropSideLinks"), behavior, CD::dropSideLinksKey(), triggers},
            // The toggle of each of the next two cards is a setting, so its
            // anchor is the anchor of the card.
            {dragScroll, CD::scrollingDragScrollGroup(), CD::enabledKey(), dragScroll},
            {QStringLiteral("scrollingDragScrollTriggerWidth"), CD::scrollingDragScrollGroup(), CD::triggerWidthKey(),
             dragScroll},
            {QStringLiteral("scrollingDragScrollDelayMs"), CD::scrollingDragScrollGroup(), CD::delayMsKey(),
             dragScroll},
            {QStringLiteral("scrollingDragScrollMaxSpeed"), CD::scrollingDragScrollGroup(), CD::maxSpeedKey(),
             dragScroll},
            {dropIndicator, drop, CD::enabledKey(), dropIndicator},
            {QStringLiteral("scrollingDropIndicatorColor"), drop, CD::colorKey(), dropIndicator},
            {QStringLiteral("scrollingDropIndicatorOpacity"), drop, CD::opacityKey(), dropIndicator},
            {QStringLiteral("scrollingDropIndicatorBorderColor"), drop, CD::borderColorKey(), dropIndicator},
            {QStringLiteral("scrollingDropIndicatorBorderWidth"), drop, CD::widthKey(), dropIndicator},
            {QStringLiteral("scrollingDropIndicatorBorderRadius"), drop, CD::radiusKey(), dropIndicator},
        };
        out += scrollingWindowHandlingCardEntries();
        // The global strip direction. The page owns the global key for its
        // dirty mark, Reset and Discard. The per-monitor overrides are not
        // config keys, and the scope chip of the card clears them.
        out += scrollingStripDirectionCardEntries();
        out += scrollingFocusCardEntries();
        return out;
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& scrollingSimplePageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString group = CD::scrollingGroup();
        const QString tabs = CD::scrollingTabIndicatorGroup();
        const QString scrolling = QStringLiteral("scrollingSimple");
        const QString simpleTabs = QStringLiteral("simpleTabs");
        return Entries{
                   // The global column width. Scrolling > Columns owns the
                   // keys, and its anchors are the same.
                   {QStringLiteral("defaultColumnWidthKind"), group, CD::defaultColumnWidthKindKey(), scrolling},
                   {QStringLiteral("defaultColumnWidthValue"), group, CD::defaultColumnWidthValueKey(), scrolling},
                   {QStringLiteral("defaultColumnWidthPresetIndex"), group, CD::defaultColumnWidthPresetIndexKey(),
                    scrolling},
                   // No row shows the list: the page reads it for the range of
                   // the preset spin box.
                   {QStringLiteral("presetColumnWidths"), group, CD::presetColumnWidthsKey()},
                   // Three settings of the tab indicator. Scrolling > Tabs owns
                   // the keys, and its anchors are the same.
                   {QStringLiteral("tabIndicatorEnabled"), tabs, CD::enabledKey(), simpleTabs},
                   {QStringLiteral("tabIndicatorStyle"), tabs, CD::styleKey(), simpleTabs},
                   {QStringLiteral("tabIndicatorPosition"), tabs, CD::positionKey(), simpleTabs},
               }
        + scrollingWindowHandlingCardEntries() + scrollingStripDirectionCardEntries() + scrollingFocusCardEntries();
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& snappingZoneSelectorPageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString group = CD::snappingZoneSelectorGroup();
        const QString enabled = QStringLiteral("zoneSelectorEnabled");
        const QString arrangement = QStringLiteral("layoutArrangement");
        // The switch is a row of its own, so its anchor is its section.
        return Entries{{enabled, group, CD::enabledKey(), enabled}} + zoneSelectorCardEntries(group)
            + Entries{
                {QStringLiteral("arrangement"), group, CD::layoutModeKey(), arrangement},
                {QStringLiteral("gridColumns"), group, CD::gridColumnsKey(), arrangement},
                {QStringLiteral("maxVisibleRows"), group, CD::maxRowsKey(), arrangement},
            };
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& scrollingZoneSelectorPageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString group = CD::scrollingZoneSelectorGroup();
        const QString enabled = QStringLiteral("scrollingZoneSelectorEnabled");
        return Entries{{enabled, group, CD::enabledKey(), enabled}} + zoneSelectorCardEntries(group);
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& windowAppearancePageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString windows = CD::windowsAppearanceGroup();
        const QString performance = CD::decorationsPerformanceGroup();
        const QString filtering = CD::decorationsWindowFilteringGroup();
        const QString gapsGroup = CD::gapsGroup();
        const QString borders = QStringLiteral("borders");
        const QString opacityTint = QStringLiteral("opacityTint");
        const QString decorations = QStringLiteral("decorations");
        const QString windowFiltering = QStringLiteral("windowFiltering");
        const QString blur = QStringLiteral("decorationBlur");
        const QString gaps = QStringLiteral("gaps");
        const QString perf = QStringLiteral("decorationPerformance");
        return Entries{
            // The toggle of each of the first two cards is a setting, so its
            // anchor is the anchor of the card.
            {borders, windows, CD::showBorderKey(), borders},
            {QStringLiteral("borderScope"), windows, CD::borderScopeKey(), borders},
            {QStringLiteral("borderWidth"), windows, CD::widthKey(), borders},
            {QStringLiteral("cornerRadius"), windows, CD::radiusKey(), borders},
            {QStringLiteral("activeBorderColor"), windows, CD::borderColorActiveKey(), borders},
            {QStringLiteral("inactiveBorderColor"), windows, CD::borderColorInactiveKey(), borders},
            {opacityTint, windows, CD::showOpacityTintKey(), opacityTint},
            {QStringLiteral("opacityTintScope"), windows, CD::opacityTintScopeKey(), opacityTint},
            {QStringLiteral("windowOpacity"), windows, CD::opacityKey(), opacityTint},
            {QStringLiteral("tintStrength"), windows, CD::tintStrengthKey(), opacityTint},
            {QStringLiteral("tintColor"), windows, CD::tintColorKey(), opacityTint},
            {QStringLiteral("hideTitleBars"), windows, CD::hideTitleBarsKey(), decorations},
            {QStringLiteral("hideTitleBarsScope"), windows, CD::titleBarScopeKey(), decorations},
            {QStringLiteral("focusFadeDuration"), windows, CD::focusFadeDurationKey(), decorations},
            {QStringLiteral("excludeTransient"), filtering, CD::transientWindowsKey(), windowFiltering},
            {QStringLiteral("minimumWindowWidth"), filtering, CD::minimumWindowWidthKey(), windowFiltering},
            {QStringLiteral("minimumWindowHeight"), filtering, CD::minimumWindowHeightKey(), windowFiltering},
            {QStringLiteral("decorationBlurQuality"), performance, CD::blurScaleMultiplierKey(), blur},
            // The Gaps card is per-monitor: its QML reads the override of the
            // screen in scope (the "gap" section of the autotile overrides)
            // before the global value of each anchor.
            {QStringLiteral("primaryGap"), gapsGroup, CD::innerGapKey(), gaps},
            {QStringLiteral("outerGap"), gapsGroup, CD::outerGapKey(), gaps},
            {QStringLiteral("perSideOuterGaps"), gapsGroup, CD::usePerSideOuterGapKey(), gaps},
            {QStringLiteral("outerGapTop"), gapsGroup, CD::outerGapTopKey(), gaps},
            {QStringLiteral("outerGapBottom"), gapsGroup, CD::outerGapBottomKey(), gaps},
            {QStringLiteral("outerGapLeft"), gapsGroup, CD::outerGapLeftKey(), gaps},
            {QStringLiteral("outerGapRight"), gapsGroup, CD::outerGapRightKey(), gaps},
            {QStringLiteral("decorationAnimateFocusedOnly"), performance, CD::animateFocusedOnlyKey(), perf},
            {QStringLiteral("decorationSuppressWhileFullscreen"), performance, CD::suppressWhileFullscreenKey(), perf},
            {QStringLiteral("decorationPauseWhenIdle"), performance, CD::pauseWhenIdleKey(), perf},
            {QStringLiteral("decorationIdleTimeout"), performance, CD::idleTimeoutSecKey(), perf},
        };
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& animationsGeneralPageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString animations = CD::animationsGroup();
        const QString filtering = CD::animationsWindowFilteringGroup();
        const QString defaults = QStringLiteral("globalAnimationDefaults");
        const QString windowFiltering = QStringLiteral("windowFiltering");
        return Entries{
            // The toggle of the Global animation defaults card is this
            // setting, so its anchor is the anchor of the card.
            {defaults, animations, CD::enabledKey(), defaults},
            // The global motion Profile is one blob. Its fields (curve,
            // duration, sequence mode, stagger, minimum distance) have rows,
            // but no row binds the blob: each row writes its field through
            // the per-field setter of Settings, which merges and clamps it.
            {QStringLiteral("animationProfile"), animations, CD::animationProfileKey()},
            {QStringLiteral("excludeTransient"), filtering, CD::transientWindowsKey(), windowFiltering},
            {QStringLiteral("excludeNotificationsAndOsds"), filtering, CD::notificationsAndOsdKey(), windowFiltering},
            {QStringLiteral("minimumWindowWidth"), filtering, CD::minimumWindowWidthKey(), windowFiltering},
            {QStringLiteral("minimumWindowHeight"), filtering, CD::minimumWindowHeightKey(), windowFiltering},
        };
    }();
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& animationsWindowsPageEntries()
{
    // The page has no row of the config file of its own. Its cards edit the
    // animation trees, which the animation part of the page owns, and a
    // row that the host adds comes from an extension of the host, with its
    // own domain.
    static const Entries entries;
    return entries;
}

const QList<PhosphorControl::ConfigEntry>& gesturesPageEntries()
{
    using CD = ConfigDefaults;
    static const Entries entries = [] {
        const QString group = CD::gesturesGroup();
        const QString general = QStringLiteral("gesturesGeneral");
        return Entries{
            {QStringLiteral("gesturesEnabled"), group, CD::enabledKey(), general},
            {QStringLiteral("gesturesNaturalScroll"), group, CD::gesturesNaturalScrollKey(), general},
            {QStringLiteral("gesturesSwipeThreshold"), group, CD::gesturesSwipeThresholdKey(), general},
            {QStringLiteral("gesturesPinchThreshold"), group, CD::gesturesPinchThresholdKey(), general},
            // File-only key with no UI row, kept here so per-page Reset and Discard cover it.
            {QStringLiteral("gesturesAxisLockDeadzone"), group, CD::gesturesAxisLockDeadzoneKey()},
            {QStringLiteral("gesturesPanSensitivity"), group, CD::gesturesPanSensitivityKey(), general},
            // The binding list is edited through the gestures part (GestureBindingsPart).
            {QStringLiteral("gesturesBindings"), group, CD::gesturesBindingsKey()},
        };
    }();
    return entries;
}

} // namespace PhosphorPlacementSettings
