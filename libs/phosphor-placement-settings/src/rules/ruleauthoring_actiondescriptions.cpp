// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Per-ACTION descriptions for the rule editor: the action-side mirror of
// fieldDescription() (ruleauthoring.cpp), surfaced as the hover tooltip on the
// action row's info icon. One concise plain-prose line per registered action
// type. The test canary (test_rule_controller) sweeps the USER-AUTHORABLE
// registered types and fails on any of those this ladder misses, so adding an
// authorable action without a description is a red test, not a silent blank.
// Types whose descriptor sets userAuthorable=false are filtered out before that
// list is built (RuleAuthoring::actionTypes(), ruleauthoring_actions.cpp) and are NOT
// covered by the canary. No descriptor in the tree sets it false today.
//
// Own translation unit rather than ruleauthoring_actions.cpp: the ladder is
// hover help, one entry per registered action type, and that file owns the
// picker side.

#include "ruleauthoring.h"
#include "placementi18n.h"

#include <PhosphorRules/RuleAction.h>
#include <PhosphorEngineRules/ActionTypes.h>

namespace PhosphorPlacementSettings::RuleAuthoring {

QString actionDescription(const QString& type)
{
    namespace ActionType = PhosphorEngineRules::ActionType;
    // ── Engine / assignment (context) ──
    if (type == ActionType::SetEngineMode) {
        return PlacementI18n::tr(
            "Sets which placement engine (snapping, tiling or scrolling) runs on the matched "
            "screen, desktop or activity.");
    }
    if (type == ActionType::SetSnappingLayout) {
        return PlacementI18n::tr("Assigns a snapping layout to the matched screen, desktop or activity.");
    }
    if (type == ActionType::SetTilingAlgorithm) {
        return PlacementI18n::tr("Assigns a tiling algorithm to the matched screen, desktop or activity.");
    }
    if (type == ActionType::SetScrollingTemplate) {
        return PlacementI18n::tr("Assigns a scrolling column template to the matched screen, desktop or activity.");
    }
    if (type == ActionType::DisableEngine) {
        return PlacementI18n::tr("Turns the named engine off for the matched screen, desktop or activity.");
    }
    if (type == ActionType::LockContext) {
        return PlacementI18n::tr("Locks the active layout for the matched context so it cannot be switched.");
    }
    if (type == ActionType::DefaultLayoutAssignment) {
        return PlacementI18n::tr(
            "Allows or suppresses the automatic default layout for the matched context. Off means "
            "no engine activates there until you assign one yourself.");
    }
    if (type == ActionType::SetOsdEnabled) {
        return PlacementI18n::tr(
            "Shows or hides on-screen displays for the matched screen, desktop or activity. Off "
            "silences the layout and navigation popups there. On shows them even when the switch "
            "for that type of display is off. When all displays are off in the settings, none shows.");
    }
    if (type == ActionType::SetDragSelectorEnabled) {
        return PlacementI18n::tr(
            "Shows or hides the drag selector popup for the matched screen, desktop or activity. "
            "Off means dragging a window near the trigger edge offers no picker there. On offers "
            "it even when the global selector toggle for that screen is off.");
    }
    // ── Placement (window) ──
    if (type == ActionType::Exclude) {
        return PlacementI18n::tr(
            "Keeps matching windows out of window management entirely, so they get no placement and no "
            "decorations.");
    }
    if (type == ActionType::ExcludePlacement) {
        return PlacementI18n::tr(
            "Keeps matching windows out of snapping, tiling and scrolling while their decorations "
            "and animations still apply.");
    }
    if (type == ActionType::ExcludeOwnWorkspace) {
        return PlacementI18n::tr(
            "Keeps matching windows on their workspace when they go fullscreen, are maximized or cover their "
            "screen with no frame. No own workspace opens for them.");
    }
    if (type == ActionType::ExcludeAnimations) {
        return PlacementI18n::tr("Turns off every window animation for matching windows.");
    }
    if (type == ActionType::ExcludeDecorations) {
        return PlacementI18n::tr(
            "Turns off the borders and decoration packs on matching windows. Placement "
            "and animations are untouched.");
    }
    if (type == ActionType::Float) {
        return PlacementI18n::tr(
            "Opens matching windows floating instead of placing them. A floated window can still "
            "be snapped or tiled by hand later.");
    }
    if (type == ActionType::SnapToZone) {
        return PlacementI18n::tr(
            "Snaps matching windows into the given zones when they open. Zones can be picked by "
            "number or by name, and a name finds that zone in whichever layout is active. Several "
            "zones span their combined area.");
    }
    if (type == ActionType::RouteToScreen) {
        return PlacementI18n::tr("Moves matching windows to a chosen monitor when they open.");
    }
    if (type == ActionType::RouteToDesktop) {
        return PlacementI18n::tr("Moves matching windows to a chosen virtual desktop when they open.");
    }
    if (type == ActionType::RouteToWorkspace) {
        // Precedence is by action, not by rule priority (ActionTypes.h,
        // RouteToWorkspace): a declared target decides the desktop over any
        // RouteToDesktop, and a workspace that exists also decides the
        // monitor over a RouteToScreen. The description says so because the
        // priority order on the Rules page would suggest otherwise.
        return PlacementI18n::tr(
            "Moves matching windows to a named workspace when they open, on whichever monitor it "
            "lives. The rule keeps following the workspace when you rename it. Once the workspace "
            "is declared, this action decides the desktop even over a desktop route from a "
            "higher-priority rule, and while the workspace exists it decides the monitor too. The "
            "rule does nothing while dynamic workspaces are off or no declared workspace matches "
            "it.");
    }
    if (type == ActionType::RestorePosition) {
        return PlacementI18n::tr(
            "Controls whether a matching floated window returns to its remembered position and "
            "monitor when it reopens, during the session or after a logout. Overrides the "
            "restore-previous-position setting of whichever engine owns the screen.");
    }
    if (type == ActionType::SetRestoreToZoneOnLogin) {
        return PlacementI18n::tr(
            "Controls whether a matching window returns to its previous zone when it reopens, during the session or "
            "after a logout. Overrides the Restore windows to their previous zone setting, so an app like a browser "
            "can be left out while every other window still restores.");
    }
    if (type == ActionType::SetRestoreSizeOnUnsnap) {
        return PlacementI18n::tr(
            "Controls whether a matching window gets its original size back when unsnapped, "
            "overriding the global setting.");
    }
    if (type == ActionType::SetUnfloatFallbackToZone) {
        return PlacementI18n::tr(
            "When a matching floating window is unfloated without a remembered zone, places it "
            "into a zone anyway. Overrides the global fallback setting for this window.");
    }
    if (type == ActionType::SetWindowLayer) {
        return PlacementI18n::tr(
            "Keeps matching windows above or below other windows, for example floating windows "
            "above tiled ones when paired with the Floating condition.");
    }
    // ── niri open rules (window, scrolling) ──
    if (type == ActionType::OpenColumnWidth) {
        return PlacementI18n::tr("Sets how much of the strip a matching window's column takes on a scrolling screen.");
    }
    if (type == ActionType::OpenWindowHeight) {
        return PlacementI18n::tr("Sets how much of its column a matching window takes when it opens.");
    }
    if (type == ActionType::OpenTabbed) {
        return PlacementI18n::tr(
            "Opens a matching window's column tabbed, or forces it normal where the default is "
            "tabbed.");
    }
    if (type == ActionType::OpenColumnPlacement) {
        return PlacementI18n::tr(
            "Chooses whether a matching window opens a standalone column, joins the focused column, or opens linked "
            "with the focused column.");
    }
    if (type == ActionType::OpenMaximized) {
        return PlacementI18n::tr(
            "Opens matching windows maximized, so their column fills the work area along the "
            "strip when they first appear.");
    }
    if (type == ActionType::OpenFocused) {
        return PlacementI18n::tr(
            "Gives matching windows keyboard focus as soon as they open, or keeps focus where it "
            "was when set to off.");
    }
    if (type == ActionType::OpenTabGroup) {
        return PlacementI18n::tr(
            "Opens matching windows as tabs of one column, named by the group. A new window joins "
            "the column that already holds a window of the same group, turning it into tabs if "
            "needed, and opens a column of its own when there is none yet. Windows from different "
            "rules share a column when the rules use the same group name.");
    }
    if (type == ActionType::OpenFullscreen) {
        return PlacementI18n::tr(
            "Opens matching windows in fullscreen mode. Off stops apps from starting in "
            "fullscreen on their own.");
    }
    if (type == ActionType::ScrollFactor) {
        return PlacementI18n::tr(
            "Scales mouse wheel and touchpad scrolling speed inside matching windows. Below 100% "
            "slows it down and above 100% speeds it up.");
    }
    if (type == ActionType::KeepPlacement) {
        return PlacementI18n::tr(
            "Keeps a matching window in the zone, tile or column where it was placed. When the window changes "
            "its own size or position, or maximizes itself, it goes back. A move or resize that you make "
            "stays.");
    }
    // ── Animation and decoration overrides (window) ──
    if (type == ActionType::OverrideAnimationShader) {
        return PlacementI18n::tr(
            "Uses a different animation shader for one event on matching windows. An empty choice "
            "turns that event's shader off for them.");
    }
    if (type == ActionType::OverrideAnimationTiming) {
        return PlacementI18n::tr("Uses a different animation duration for one event on matching windows.");
    }
    if (type == ActionType::OverrideAnimationCurve) {
        return PlacementI18n::tr("Uses a different easing curve for one event on matching windows.");
    }
    if (type == ActionType::OverrideDecorationChain) {
        return PlacementI18n::tr(
            "Replaces the decoration packs drawn on matching windows. An empty list removes their "
            "decorations.");
    }
    if (type == ActionType::SetOpacity) {
        return PlacementI18n::tr(
            "Dims matching windows to the given opacity. It takes effect only while the opacity and "
            "tint layer is on for the window, either from the global setting or from an Opacity "
            "and tint rule. A window with its own decoration chain dims through that chain's pack "
            "parameters instead.");
    }
    if (type == ActionType::SetOpacityTintVisible) {
        return PlacementI18n::tr(
            "Turns the opacity and tint layer on or off for matching windows. The Opacity, Tint "
            "strength, and Tint color rules need this layer on to have any effect.");
    }
    if (type == ActionType::SetTintStrength) {
        return PlacementI18n::tr(
            "Sets how strongly the tint colors matching windows. Takes effect only while the "
            "opacity and tint layer is on for the window.");
    }
    if (type == ActionType::SetTintColor) {
        return PlacementI18n::tr(
            "Sets the tint color for matching windows. Takes effect only while the opacity and "
            "tint layer is on for the window.");
    }
    // ── Border and title bar (window) ──
    if (type == ActionType::SetHideTitleBar) {
        return PlacementI18n::tr(
            "Shows or hides the title bar on matching windows. On forces it visible even where a "
            "mode would hide it.");
    }
    if (type == ActionType::SetBorderVisible) {
        return PlacementI18n::tr("Shows or hides the border on matching windows.");
    }
    if (type == ActionType::SetBorderWidth) {
        return PlacementI18n::tr("Sets the border thickness on matching windows.");
    }
    if (type == ActionType::SetBorderRadius) {
        return PlacementI18n::tr("Sets the border corner radius on matching windows.");
    }
    if (type == ActionType::SetBorderColorActive) {
        return PlacementI18n::tr("Sets the border color for matching windows while they are focused.");
    }
    if (type == ActionType::SetBorderColorInactive) {
        return PlacementI18n::tr("Sets the border color for matching windows while they are not focused.");
    }
    // ── Overlay (context) ──
    if (type == ActionType::OverrideOverlayShader) {
        return PlacementI18n::tr("Uses a different zone overlay shader for the matched screen, desktop or activity.");
    }
    if (type == ActionType::OverrideOverlayStyle) {
        return PlacementI18n::tr(
            "Switches the zone overlay between zone rectangles and the layout preview for the "
            "matched context.");
    }
    if (type == ActionType::SetOverlayHighlightColor) {
        return PlacementI18n::tr("Sets the highlighted zone color of the overlay for the matched context.");
    }
    if (type == ActionType::SetOverlayInactiveColor) {
        return PlacementI18n::tr("Sets the inactive zone color of the overlay for the matched context.");
    }
    if (type == ActionType::SetOverlayBorderColor) {
        return PlacementI18n::tr("Sets the zone border color of the overlay for the matched context.");
    }
    if (type == ActionType::SetOverlayActiveOpacity) {
        return PlacementI18n::tr("Sets the highlighted zone opacity of the overlay for the matched context.");
    }
    if (type == ActionType::SetOverlayInactiveOpacity) {
        return PlacementI18n::tr("Sets the inactive zone opacity of the overlay for the matched context.");
    }
    if (type == ActionType::SetOverlayBorderWidth) {
        return PlacementI18n::tr("Sets the zone border thickness of the overlay for the matched context.");
    }
    if (type == ActionType::SetOverlayBorderRadius) {
        return PlacementI18n::tr("Sets the zone corner radius of the overlay for the matched context.");
    }
    if (type == ActionType::SetOverlayShowZoneNumbers) {
        return PlacementI18n::tr("Shows or hides the zone numbers on the overlay for the matched context.");
    }
    // ── Gaps (context) ──
    if (type == ActionType::SetInnerGap) {
        return PlacementI18n::tr("Sets the gap between zones for the matched screen, desktop or activity.");
    }
    if (type == ActionType::SetOuterGap) {
        return PlacementI18n::tr("Sets the uniform gap around the screen edge for the matched context.");
    }
    if (type == ActionType::SetUsePerSideOuterGap) {
        return PlacementI18n::tr("Switches the matched context between one uniform outer gap and per-side outer gaps.");
    }
    if (type == ActionType::SetOuterGapTop) {
        return PlacementI18n::tr("Sets the top outer gap for the matched context.");
    }
    if (type == ActionType::SetOuterGapBottom) {
        return PlacementI18n::tr("Sets the bottom outer gap for the matched context.");
    }
    if (type == ActionType::SetOuterGapLeft) {
        return PlacementI18n::tr("Sets the left outer gap for the matched context.");
    }
    if (type == ActionType::SetOuterGapRight) {
        return PlacementI18n::tr("Sets the right outer gap for the matched context.");
    }
    // ── Tiling parameters (context) ──
    if (type == ActionType::SetMaxWindows) {
        return PlacementI18n::tr("Caps how many windows the tiling algorithm arranges on the matched context.");
    }
    if (type == ActionType::SetSplitRatio) {
        return PlacementI18n::tr("Sets the master area split ratio for the matched context.");
    }
    if (type == ActionType::SetMasterCount) {
        return PlacementI18n::tr("Sets how many windows the master area holds for the matched context.");
    }
    if (type == ActionType::SetInsertPosition) {
        return PlacementI18n::tr("Chooses where newly opened windows enter the tiling stack for the matched context.");
    }
    if (type == ActionType::SetOverflowBehavior) {
        return PlacementI18n::tr(
            "Chooses what happens to windows past the cap for the matched context. They can float, "
            "ignore the cap, or move to another screen or desktop.");
    }
    if (type == ActionType::SetDragBehavior) {
        return PlacementI18n::tr(
            "Chooses whether dragging a tiled window floats it out or swaps it within the stack "
            "for the matched context.");
    }
    if (type == ActionType::SetAlgorithmParam) {
        return PlacementI18n::tr(
            "Overrides a tiling algorithm's own parameters for the matched context. Applies only "
            "while that algorithm is active there.");
    }
    // ── Scrolling parameters (context) ──
    if (type == ActionType::SetScrollDefaultColumnWidth) {
        return PlacementI18n::tr(
            "Sets how much of the strip newly opened columns take on the matched scrolling context.");
    }
    if (type == ActionType::SetCenterFocusedColumn) {
        return PlacementI18n::tr(
            "Chooses when the scrolling view re-centers on the focused column for the matched "
            "context.");
    }
    if (type == ActionType::SetScrollDefaultColumnDisplay) {
        return PlacementI18n::tr(
            "Chooses whether new columns show their windows divided across the strip or tabbed on "
            "the matched context.");
    }
    if (type == ActionType::SetScrollInsertPosition) {
        return PlacementI18n::tr("Chooses where a new window's column enters the strip for the matched context.");
    }
    if (type == ActionType::SetScrollDefaultWindowHeight) {
        return PlacementI18n::tr("Sets how much of their column newly opened windows take for the matched context.");
    }
    if (type == ActionType::SetScrollAlwaysCenterSingleColumn) {
        return PlacementI18n::tr(
            "Centers a column on the matched context whenever it is the only one on the strip, "
            "whatever the centering policy says.");
    }
    if (type == ActionType::SetScrollCenterShortColumns) {
        return PlacementI18n::tr(
            "Centers a column on the matched context when its windows do not fill the screen, "
            "rather than leaving the unused space at the end of the column.");
    }
    if (type == ActionType::SetScrollRespectMinimumSize) {
        return PlacementI18n::tr(
            "Keeps columns on the matched context at least as large as each window's minimum size, and "
            "grows a column to fit a window that stays larger than it. Off lets a column go smaller, which "
            "the compositor then clamps on its own.");
    }
    if (type == ActionType::SetScrollCropStraddlers) {
        return PlacementI18n::tr(
            "Clips a column that hangs over the screen edge on the matched context so only the "
            "on-screen part is drawn. The column keeps its real size, so scrolling is unchanged.");
    }
    if (type == ActionType::SetScrollFocusNewWindows) {
        return PlacementI18n::tr(
            "Gives windows opening on the matched context keyboard focus. A per-window Focus window "
            "rule still wins over this.");
    }
    if (type == ActionType::SetScrollSmartGaps) {
        return PlacementI18n::tr(
            "Removes the outer gaps on the matched context while a single column is on the strip. The column "
            "keeps its own width, so it sits against one screen edge instead of growing to fill the screen.");
    }
    if (type == ActionType::SetScrollDropSideLinks) {
        return PlacementI18n::tr(
            "Links a dragged window dropped in a column's inner side band with that column on the matched "
            "context. When off, side-band drops outside an existing linked column group create a standalone column.");
    }
    if (type == ActionType::SetScrollFocusFollowsMouse) {
        return PlacementI18n::tr(
            "Focuses whichever column the pointer moves over on the matched context, without a "
            "click. Covers scrolling screens only, so snapping and tiling screens keep following "
            "the global setting.");
    }
    if (type == ActionType::SetScrollFocusFollowsMouseMaxScroll) {
        return PlacementI18n::tr(
            "Caps how far the strip may scroll on the matched context when the pointer moves "
            "onto a column that is partly off screen. Past the cap the pointer is ignored and "
            "focus stays put. At 100% nothing is ignored.");
    }
    if (type == ActionType::SetScrollStickyWindowHandling) {
        return PlacementI18n::tr(
            "Chooses how the matched context treats windows shown on all desktops. Anything other "
            "than treating them as normal keeps them floating instead of in a column.");
    }
    if (type == ActionType::SetScrollStripAxis) {
        return PlacementI18n::tr(
            "Chooses which way the matched context's strip runs, overriding the Strip direction "
            "setting and any per-monitor choice. Match the screen shape resolves from the usable "
            "area, so the rule can hand a pinned monitor back to that option for one desktop "
            "or activity.",
            "'Match the screen shape' must stay identical to the option label shown in the picker");
    }
    // ── Tab indicator (context + window colors) ──
    if (type == ActionType::SetTabIndicatorEnabled) {
        return PlacementI18n::tr("Shows or hides the tab indicator on tabbed columns for the matched context.");
    }
    if (type == ActionType::SetTabIndicatorStyle) {
        return PlacementI18n::tr(
            "Switches the tab indicator between a segment bar and titled chips for the matched "
            "context.");
    }
    if (type == ActionType::SetTabIndicatorPosition) {
        return PlacementI18n::tr("Chooses which column edge the tab indicator runs along for the matched context.");
    }
    if (type == ActionType::SetTabIndicatorHideWhenSingleTab) {
        return PlacementI18n::tr(
            "Shows or hides the tab indicator when a tabbed column holds only one window, for the "
            "matched context.");
    }
    if (type == ActionType::SetTabIndicatorPlaceWithinColumn) {
        return PlacementI18n::tr(
            "Reserves the tab indicator's space inside the column instead of drawing beside it, "
            "for the matched context.");
    }
    if (type == ActionType::SetTabIndicatorGap) {
        return PlacementI18n::tr(
            "Sets the gap between the tab indicator and the window for the matched context. A "
            "negative gap draws it over the window.");
    }
    if (type == ActionType::SetTabIndicatorWidth) {
        return PlacementI18n::tr("Sets the tab indicator's thickness for the matched context.");
    }
    if (type == ActionType::SetTabIndicatorLength) {
        return PlacementI18n::tr("Sets how much of the column edge the tab indicator spans for the matched context.");
    }
    if (type == ActionType::SetTabIndicatorGapsBetweenTabs) {
        return PlacementI18n::tr("Sets the gap between individual tabs for the matched context.");
    }
    if (type == ActionType::SetTabIndicatorCornerRadius) {
        return PlacementI18n::tr("Sets the corner radius of each tab for the matched context.");
    }
    if (type == ActionType::SetTabIndicatorActiveColor) {
        return PlacementI18n::tr("Sets the active tab color for the matched context.");
    }
    if (type == ActionType::SetTabIndicatorInactiveColor) {
        return PlacementI18n::tr("Sets the inactive tab color for the matched context.");
    }
    if (type == ActionType::SetTabIndicatorUrgentColor) {
        return PlacementI18n::tr("Sets the color of a tab whose window asks for attention, for the matched context.");
    }
    if (type == ActionType::SetTabIndicatorFontFamily) {
        return PlacementI18n::tr(
            "Sets the font the tab labels are drawn in for the matched context. Leave it empty to "
            "use the system font. A segment bar draws no labels, so it ignores this.");
    }
    if (type == ActionType::SetTabIndicatorFontWeight) {
        return PlacementI18n::tr(
            "Sets how heavy the tab label text is for the matched context, from 100 for the "
            "thinnest weight up to 900 for the boldest. A segment bar draws no labels, so it "
            "ignores this.");
    }
    if (type == ActionType::SetTabIndicatorFontItalic) {
        return PlacementI18n::tr(
            "Draws the tab labels in italic for the matched context. A segment bar draws no "
            "labels, so it ignores this.");
    }
    if (type == ActionType::SetTabIndicatorFontUnderline) {
        return PlacementI18n::tr(
            "Underlines the tab labels for the matched context. A segment bar draws no labels, so "
            "it ignores this.");
    }
    if (type == ActionType::SetTabIndicatorFontStrikeout) {
        return PlacementI18n::tr(
            "Draws a line through the tab labels for the matched context. A segment bar draws no "
            "labels, so it ignores this.");
    }
    if (type == ActionType::TabColorActive) {
        return PlacementI18n::tr("Recolors a matching window's own tab while it is the active one.");
    }
    if (type == ActionType::TabColorInactive) {
        return PlacementI18n::tr("Recolors a matching window's own tab while another tab is active.");
    }
    if (type == ActionType::TabColorUrgent) {
        return PlacementI18n::tr("Recolors a matching window's own tab while it asks for attention.");
    }
    // ── Drop indicator (context + window colors) ──
    if (type == ActionType::SetDropIndicatorEnabled) {
        return PlacementI18n::tr("Shows or hides the drop indicator during drag re-inserts for the matched context.");
    }
    if (type == ActionType::SetDropIndicatorColor) {
        return PlacementI18n::tr("Sets the drop indicator's fill color for the matched context.");
    }
    if (type == ActionType::SetDropIndicatorBorderColor) {
        return PlacementI18n::tr("Sets the drop indicator's border color for the matched context.");
    }
    if (type == ActionType::SetDropIndicatorOpacity) {
        return PlacementI18n::tr("Sets the drop indicator's fill opacity for the matched context.");
    }
    if (type == ActionType::SetDropIndicatorBorderWidth) {
        return PlacementI18n::tr("Sets the drop indicator's border thickness for the matched context.");
    }
    if (type == ActionType::SetDropIndicatorBorderRadius) {
        return PlacementI18n::tr("Sets the drop indicator's corner radius for the matched context.");
    }
    if (type == ActionType::DropIndicatorColor) {
        return PlacementI18n::tr("Recolors the drop indicator's fill while a matching window is being dragged.");
    }
    if (type == ActionType::DropIndicatorBorderColor) {
        return PlacementI18n::tr("Recolors the drop indicator's border while a matching window is being dragged.");
    }
    return QString();
}

} // namespace PhosphorPlacementSettings::RuleAuthoring
