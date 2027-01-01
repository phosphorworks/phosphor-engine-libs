// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The action-TYPE half of the action-authoring surface: the picker category
// dispatch, the per-type display labels, and the assembled type list the
// editor's action picker renders. The per-PARAMETER half (labels, hints,
// schema, default payloads) lives in ruleauthoring_actionparams.cpp and the
// per-type hover help in ruleauthoring_actiondescriptions.cpp, one ladder per
// file.

#include "ruleauthoring.h"
#include "ruleauthoring_p.h"

#include "rulemodel.h"

#include "placementi18n.h"

#include <PhosphorRules/RuleAction.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>

#include <QLatin1StringView>
#include <QList>

#include <algorithm>

namespace PhosphorPlacementSettings::RuleAuthoring {

namespace {

namespace ActionType = PhosphorEngineRules::ActionType;
using PhosphorRules::RuleAction;

// Picker order for every subject group in the action picker.
//
// The context-domain groups come first (0-6), followed by the window-domain
// groups (7-12). Keep these in lockstep with each action's domain in
// phosphor-engine-rules: no group may mix context and window actions.
constexpr int kOrderModeAndLayout = 0;
constexpr int kOrderTiling = 1;
constexpr int kOrderScrolling = 2;
constexpr int kOrderTabIndicator = 3;
constexpr int kOrderDropIndicator = 4;
constexpr int kOrderZones = 5;
constexpr int kOrderGaps = 6;
constexpr int kOrderWindowPlace = 7;
constexpr int kOrderWindowNewColumn = 8;
constexpr int kOrderWindowLook = 9;
constexpr int kOrderWindowTabColor = 10;
constexpr int kOrderWindowAnimation = 11;
constexpr int kOrderWindowBehavior = 12;
constexpr int kOrderOther = 99;

/// Group an action type into a picker subject group.
///
/// The context side groups by subject: Mode and layout, Tiling, Scrolling,
/// Tab indicator, Drop indicator, Zones, and Gaps. The window side groups into
/// six "Window, <subject>" groups: Window, place; Window, new column;
/// Window, look; Window, tab color; Window, animation; and Window, behavior.
///
/// Three descriptor categories straddle the two domains and carry per-type
/// dispatch for it: `layoutEngine` (the per-window Open* actions are
/// window-domain), `tabIndicator` and `dropIndicator` (their per-window colors
/// are window-domain while the rest of each family is context-domain).
///
/// Takes the descriptor's @p cat rather than re-fetching it: `ActionRegistry::
/// descriptor` returns by value and an ActionDescriptor carries three
/// std::functions, a QStringList and a QList, so the copy allocates. The sole
/// caller has already fetched the descriptor to test `userAuthorable`.
PickerCategory actionCategory(const QString& type, const QString& cat)
{
    if (cat == QLatin1String("gap")) {
        return {PlacementI18n::tr("Gaps"), kOrderGaps};
    }
    if (cat == QLatin1String("layoutEngine")) {
        if (type == ActionType::SetMaxWindows || type == ActionType::SetSplitRatio || type == ActionType::SetMasterCount
            || type == ActionType::SetInsertPosition || type == ActionType::SetOverflowBehavior
            || type == ActionType::SetDragBehavior) {
            return {PlacementI18n::tr("Tiling"), kOrderTiling};
        }
        if (type == ActionType::SetScrollDefaultColumnWidth || type == ActionType::SetCenterFocusedColumn
            || type == ActionType::SetScrollDefaultColumnDisplay || type == ActionType::SetScrollInsertPosition
            || type == ActionType::SetScrollDefaultWindowHeight || type == ActionType::SetScrollAlwaysCenterSingleColumn
            || type == ActionType::SetScrollCenterShortColumns || type == ActionType::SetScrollRespectMinimumSize
            || type == ActionType::SetScrollCropStraddlers || type == ActionType::SetScrollFocusNewWindows
            || type == ActionType::SetScrollSmartGaps || type == ActionType::SetScrollFocusFollowsMouse
            || type == ActionType::SetScrollFocusFollowsMouseMaxScroll
            || type == ActionType::SetScrollStickyWindowHandling || type == ActionType::SetScrollStripAxis
            || type == ActionType::SetScrollDropSideLinks) {
            return {PlacementI18n::tr("Scrolling", "tiling mode name"), kOrderScrolling};
        }
        // Per-window open actions belong to the window-domain "Window, new column" group.
        if (type == ActionType::OpenColumnWidth || type == ActionType::OpenTabbed
            || type == ActionType::OpenColumnPlacement || type == ActionType::OpenWindowHeight
            || type == ActionType::OpenMaximized || type == ActionType::OpenFocused || type == ActionType::OpenTabGroup
            || type == ActionType::OpenFullscreen) {
            return {PlacementI18n::tr("Window, new column"), kOrderWindowNewColumn};
        }
        // Mode, layout, algorithm, template, lock and disable controls.
        return {PlacementI18n::tr("Mode and layout"), kOrderModeAndLayout};
    }
    if (cat == QLatin1String("tabIndicator")) {
        if (type == ActionType::TabColorActive || type == ActionType::TabColorInactive
            || type == ActionType::TabColorUrgent) {
            return {PlacementI18n::tr("Window, tab color"), kOrderWindowTabColor};
        }
        return {PlacementI18n::tr("Tab indicator"), kOrderTabIndicator};
    }
    if (cat == QLatin1String("dropIndicator")) {
        if (type == ActionType::DropIndicatorColor || type == ActionType::DropIndicatorBorderColor) {
            return {PlacementI18n::tr("Window, tab color"), kOrderWindowTabColor};
        }
        return {PlacementI18n::tr("Drop indicator"), kOrderDropIndicator};
    }
    if (cat == QLatin1String("overlay")) {
        if (type == ActionType::SetOsdEnabled || type == ActionType::SetDragSelectorEnabled) {
            return {PlacementI18n::tr("Mode and layout"), kOrderModeAndLayout};
        }
        return {PlacementI18n::tr("Zones"), kOrderZones};
    }
    if (cat == QLatin1String("animation")) {
        return {PlacementI18n::tr("Window, animation"), kOrderWindowAnimation};
    }
    if (cat == QLatin1String("appearance") || cat == QLatin1String("borderAppearance")) {
        return {PlacementI18n::tr("Window, look"), kOrderWindowLook};
    }
    if (cat == QLatin1String("windowManagement")) {
        if (type == ActionType::SetWindowLayer || type == ActionType::ScrollFactor) {
            return {PlacementI18n::tr("Window, behavior"), kOrderWindowBehavior};
        }
        return {PlacementI18n::tr("Window, place"), kOrderWindowPlace};
    }
    // Reachable only for a descriptor category that does not exist yet.
    return {PlacementI18n::tr("Other"), kOrderOther};
}

QString actionTypeLabelImpl(const QString& type)
{
    if (type == ActionType::SetEngineMode) {
        return PlacementI18n::tr("Mode");
    }
    if (type == ActionType::SetSnappingLayout) {
        return PlacementI18n::tr("Layout");
    }
    if (type == ActionType::SetTilingAlgorithm) {
        return PlacementI18n::tr("Algorithm");
    }
    if (type == ActionType::SetScrollingTemplate) {
        return PlacementI18n::tr("Template");
    }
    if (type == ActionType::SetMaxWindows) {
        return PlacementI18n::tr("Maximum windows");
    }
    if (type == ActionType::SetSplitRatio) {
        return PlacementI18n::tr("Main area size");
    }
    if (type == ActionType::SetMasterCount) {
        return PlacementI18n::tr("Windows in main area");
    }
    if (type == ActionType::SetInsertPosition) {
        return PlacementI18n::tr("New window placement");
    }
    if (type == ActionType::SetOverflowBehavior) {
        return PlacementI18n::tr("When there is no room");
    }
    if (type == ActionType::SetDragBehavior) {
        return PlacementI18n::tr("Drag without key");
    }
    if (type == ActionType::SetAlgorithmParam) {
        return PlacementI18n::tr("Algorithm parameter");
    }
    if (type == ActionType::SetScrollDefaultColumnWidth) {
        return PlacementI18n::tr("Default column width");
    }
    if (type == ActionType::SetCenterFocusedColumn) {
        return PlacementI18n::tr("Center focused column");
    }
    if (type == ActionType::SetScrollDefaultColumnDisplay) {
        return PlacementI18n::tr("Open new columns as");
    }
    if (type == ActionType::SetScrollInsertPosition) {
        return PlacementI18n::tr("New column position");
    }
    if (type == ActionType::SetScrollDefaultWindowHeight) {
        return PlacementI18n::tr("Default window height");
    }
    if (type == ActionType::OpenColumnWidth) {
        return PlacementI18n::tr("Column width");
    }
    if (type == ActionType::OpenWindowHeight) {
        return PlacementI18n::tr("Window height");
    }
    if (type == ActionType::OpenTabbed) {
        return PlacementI18n::tr("Open as tab");
    }
    if (type == ActionType::OpenColumnPlacement) {
        return PlacementI18n::tr("Strip position");
    }
    if (type == ActionType::SetScrollAlwaysCenterSingleColumn) {
        return PlacementI18n::tr("Center single column");
    }
    if (type == ActionType::SetScrollCenterShortColumns) {
        return PlacementI18n::tr("Center short columns");
    }
    if (type == ActionType::SetScrollRespectMinimumSize) {
        return PlacementI18n::tr("Respect minimum window size");
    }
    if (type == ActionType::SetScrollCropStraddlers) {
        return PlacementI18n::tr("Crop columns at screen edge");
    }
    if (type == ActionType::SetScrollDropSideLinks) {
        return PlacementI18n::tr("Link columns when dropped side by side");
    }
    if (type == ActionType::SetScrollFocusNewWindows) {
        return PlacementI18n::tr("Focus new windows");
    }
    if (type == ActionType::SetScrollSmartGaps) {
        return PlacementI18n::tr("Smart gaps");
    }
    if (type == ActionType::SetScrollFocusFollowsMouse) {
        return PlacementI18n::tr("Focus follows mouse");
    }
    if (type == ActionType::SetScrollFocusFollowsMouseMaxScroll) {
        return PlacementI18n::tr("Maximum scroll when focus follows mouse");
    }
    if (type == ActionType::SetScrollStickyWindowHandling) {
        return PlacementI18n::tr("Windows on all workspaces");
    }
    if (type == ActionType::SetScrollStripAxis) {
        return PlacementI18n::tr("Strip direction");
    }
    if (type == ActionType::OpenMaximized) {
        return PlacementI18n::tr("Open maximized");
    }
    if (type == ActionType::OpenFocused) {
        return PlacementI18n::tr("Focus window");
    }
    if (type == ActionType::OpenTabGroup) {
        return PlacementI18n::tr("Open in tab group");
    }
    if (type == ActionType::OpenFullscreen) {
        return PlacementI18n::tr("Open fullscreen");
    }
    if (type == ActionType::SetTabIndicatorEnabled) {
        return PlacementI18n::tr("Tab indicator");
    }
    if (type == ActionType::SetTabIndicatorStyle) {
        return PlacementI18n::tr("Style");
    }
    if (type == ActionType::SetTabIndicatorPosition) {
        return PlacementI18n::tr("Position");
    }
    if (type == ActionType::SetTabIndicatorHideWhenSingleTab) {
        return PlacementI18n::tr("Include single-window columns");
    }
    if (type == ActionType::SetTabIndicatorPlaceWithinColumn) {
        return PlacementI18n::tr("Reserve space inside column");
    }
    if (type == ActionType::SetTabIndicatorGap) {
        return PlacementI18n::tr("Gap to window");
    }
    if (type == ActionType::SetTabIndicatorWidth) {
        return PlacementI18n::tr("Thickness");
    }
    if (type == ActionType::SetTabIndicatorLength) {
        return PlacementI18n::tr("Length");
    }
    if (type == ActionType::SetTabIndicatorGapsBetweenTabs) {
        return PlacementI18n::tr("Gap between tabs");
    }
    if (type == ActionType::SetTabIndicatorCornerRadius) {
        return PlacementI18n::tr("Tab corner radius");
    }
    if (type == ActionType::SetTabIndicatorActiveColor) {
        return PlacementI18n::tr("Active tab");
    }
    if (type == ActionType::SetTabIndicatorInactiveColor) {
        return PlacementI18n::tr("Inactive tab");
    }
    if (type == ActionType::SetTabIndicatorUrgentColor) {
        return PlacementI18n::tr("Urgent tab");
    }
    if (type == ActionType::SetTabIndicatorFontFamily) {
        return PlacementI18n::tr("Tab font");
    }
    if (type == ActionType::SetTabIndicatorFontWeight) {
        return PlacementI18n::tr("Tab font weight");
    }
    if (type == ActionType::SetTabIndicatorFontItalic) {
        return PlacementI18n::tr("Italic tab names");
    }
    if (type == ActionType::SetTabIndicatorFontUnderline) {
        return PlacementI18n::tr("Underlined tab names");
    }
    if (type == ActionType::SetTabIndicatorFontStrikeout) {
        return PlacementI18n::tr("Struck-through tab names");
    }
    if (type == ActionType::TabColorActive) {
        return PlacementI18n::tr("Active tab color");
    }
    if (type == ActionType::TabColorInactive) {
        return PlacementI18n::tr("Inactive tab color");
    }
    if (type == ActionType::TabColorUrgent) {
        return PlacementI18n::tr("Urgent tab color");
    }
    if (type == ActionType::SetDropIndicatorEnabled) {
        return PlacementI18n::tr("Drop indicator");
    }
    if (type == ActionType::SetDropIndicatorColor) {
        return PlacementI18n::tr("Indicator fill");
    }
    if (type == ActionType::SetDropIndicatorBorderColor) {
        return PlacementI18n::tr("Indicator border");
    }
    if (type == ActionType::SetDropIndicatorOpacity) {
        return PlacementI18n::tr("Indicator opacity");
    }
    if (type == ActionType::SetDropIndicatorBorderWidth) {
        return PlacementI18n::tr("Indicator border width");
    }
    if (type == ActionType::SetDropIndicatorBorderRadius) {
        return PlacementI18n::tr("Indicator corner radius");
    }
    if (type == ActionType::DropIndicatorColor) {
        return PlacementI18n::tr("Drop indicator fill");
    }
    if (type == ActionType::DropIndicatorBorderColor) {
        return PlacementI18n::tr("Drop indicator border");
    }
    if (type == ActionType::DisableEngine) {
        return PlacementI18n::tr("Disable placement");
    }
    if (type == ActionType::LockContext) {
        return PlacementI18n::tr("Lock layout");
    }
    if (type == ActionType::DefaultLayoutAssignment) {
        return PlacementI18n::tr("Default layout");
    }
    if (type == ActionType::Exclude) {
        return PlacementI18n::tr("Exclude window");
    }
    if (type == ActionType::ExcludePlacement) {
        return PlacementI18n::tr("Exclude from placement");
    }
    if (type == ActionType::ExcludeOwnWorkspace) {
        return PlacementI18n::tr("No dedicated workspace");
    }
    if (type == ActionType::Float) {
        return PlacementI18n::tr("Float window");
    }
    if (type == ActionType::SnapToZone) {
        return PlacementI18n::tr("Snap to zones");
    }
    if (type == ActionType::RestorePosition) {
        return PlacementI18n::tr("Restore floating windows");
    }
    if (type == ActionType::SetRestoreToZoneOnLogin) {
        return PlacementI18n::tr("Restore placed windows");
    }
    if (type == ActionType::SetRestoreSizeOnUnsnap) {
        return PlacementI18n::tr("Restore size when leaving a zone");
    }
    if (type == ActionType::SetUnfloatFallbackToZone) {
        return PlacementI18n::tr("Return to zone after floating");
    }
    if (type == ActionType::SetWindowLayer) {
        return PlacementI18n::tr("Above or below other windows");
    }
    if (type == ActionType::ScrollFactor) {
        return PlacementI18n::tr("Scroll speed");
    }
    if (type == ActionType::KeepPlacement) {
        return PlacementI18n::tr("Keep window in place");
    }
    if (type == ActionType::SetOsdEnabled) {
        return PlacementI18n::tr("On-screen displays");
    }
    if (type == ActionType::SetDragSelectorEnabled) {
        return PlacementI18n::tr("Drag selector");
    }
    if (type == ActionType::OverrideAnimationShader) {
        return PlacementI18n::tr("Effect");
    }
    if (type == ActionType::OverrideDecorationChain) {
        return PlacementI18n::tr("Decorations");
    }
    if (type == ActionType::OverrideAnimationTiming) {
        return PlacementI18n::tr("Duration");
    }
    if (type == ActionType::OverrideAnimationCurve) {
        return PlacementI18n::tr("Curve");
    }
    if (type == ActionType::SetOpacity) {
        return PlacementI18n::tr("Opacity");
    }
    if (type == ActionType::OverrideOverlayShader) {
        return PlacementI18n::tr("Zone shader");
    }
    if (type == ActionType::OverrideOverlayStyle) {
        return PlacementI18n::tr("Zone style");
    }
    if (type == ActionType::SetOverlayHighlightColor) {
        return PlacementI18n::tr("Color under pointer");
    }
    if (type == ActionType::SetOverlayInactiveColor) {
        return PlacementI18n::tr("Color of other zones");
    }
    if (type == ActionType::SetOverlayBorderColor) {
        return PlacementI18n::tr("Zone border color");
    }
    if (type == ActionType::SetOverlayActiveOpacity) {
        return PlacementI18n::tr("Opacity under pointer");
    }
    if (type == ActionType::SetOverlayInactiveOpacity) {
        return PlacementI18n::tr("Opacity of other zones");
    }
    if (type == ActionType::SetOverlayBorderWidth) {
        return PlacementI18n::tr("Zone border width");
    }
    if (type == ActionType::SetOverlayBorderRadius) {
        return PlacementI18n::tr("Zone corner radius");
    }
    if (type == ActionType::SetOverlayShowZoneNumbers) {
        return PlacementI18n::tr("Zone numbers");
    }
    if (type == ActionType::ExcludeAnimations) {
        return PlacementI18n::tr("No animations");
    }
    if (type == ActionType::ExcludeDecorations) {
        return PlacementI18n::tr("No decorations");
    }
    if (type == ActionType::SetHideTitleBar) {
        return PlacementI18n::tr("Title bar");
    }
    if (type == ActionType::SetBorderVisible) {
        return PlacementI18n::tr("Border");
    }
    if (type == ActionType::SetBorderWidth) {
        return PlacementI18n::tr("Border width");
    }
    if (type == ActionType::SetBorderRadius) {
        return PlacementI18n::tr("Corner radius");
    }
    if (type == ActionType::SetBorderColorActive) {
        return PlacementI18n::tr("Focused border color");
    }
    if (type == ActionType::SetBorderColorInactive) {
        return PlacementI18n::tr("Unfocused border color");
    }
    if (type == ActionType::SetOpacityTintVisible) {
        return PlacementI18n::tr("Opacity and tint");
    }
    if (type == ActionType::SetTintStrength) {
        return PlacementI18n::tr("Tint strength");
    }
    if (type == ActionType::SetTintColor) {
        return PlacementI18n::tr("Tint color");
    }
    if (type == ActionType::SetInnerGap) {
        return PlacementI18n::tr("Gap between windows");
    }
    if (type == ActionType::SetOuterGap) {
        return PlacementI18n::tr("Gap at screen edges");
    }
    if (type == ActionType::SetUsePerSideOuterGap) {
        return PlacementI18n::tr("Custom gap for each edge");
    }
    if (type == ActionType::SetOuterGapTop) {
        return PlacementI18n::tr("Top gap");
    }
    if (type == ActionType::SetOuterGapBottom) {
        return PlacementI18n::tr("Bottom gap");
    }
    if (type == ActionType::SetOuterGapLeft) {
        return PlacementI18n::tr("Left gap");
    }
    if (type == ActionType::SetOuterGapRight) {
        return PlacementI18n::tr("Right gap");
    }
    if (type == ActionType::RouteToScreen) {
        return PlacementI18n::tr("Open on screen");
    }
    if (type == ActionType::RouteToDesktop) {
        return PlacementI18n::tr("Open on workspace");
    }
    if (type == ActionType::RouteToWorkspace) {
        return PlacementI18n::tr("Open on named workspace");
    }
    return RuleModel::actionTypeFallbackLabel(type);
}

} // namespace

QString boolActionStateLabel(const QString& type, bool on)
{
    if (type == ActionType::RestorePosition) {
        return on ? PlacementI18n::tr("Restore previous position")
                  : PlacementI18n::tr("Don't restore previous position");
    }
    if (type == ActionType::SetRestoreToZoneOnLogin) {
        return on ? PlacementI18n::tr("Restore to previous zone") : PlacementI18n::tr("Don't restore to previous zone");
    }
    if (type == ActionType::SetRestoreSizeOnUnsnap) {
        return on ? PlacementI18n::tr("Restore size on unsnap") : PlacementI18n::tr("Keep zone size on unsnap");
    }
    if (type == ActionType::SetUnfloatFallbackToZone) {
        return on ? PlacementI18n::tr("Fall back to a zone on unfloat")
                  : PlacementI18n::tr("Stay floating when no zone is remembered");
    }
    if (type == ActionType::KeepPlacement) {
        return on ? PlacementI18n::tr("Keep window in place") : PlacementI18n::tr("Don't keep window in place");
    }
    if (type == ActionType::SetHideTitleBar) {
        return on ? PlacementI18n::tr("Hide title bars") : PlacementI18n::tr("Show title bars");
    }
    if (type == ActionType::LockContext) {
        return on ? PlacementI18n::tr("Lock layout") : PlacementI18n::tr("Don't lock layout");
    }
    if (type == ActionType::DefaultLayoutAssignment) {
        return on ? PlacementI18n::tr("Assign default layout") : PlacementI18n::tr("Don't assign default layout");
    }
    if (type == ActionType::SetBorderVisible) {
        return on ? PlacementI18n::tr("Show border") : PlacementI18n::tr("Hide border");
    }
    if (type == ActionType::SetOpacityTintVisible) {
        return on ? PlacementI18n::tr("Show opacity and tint") : PlacementI18n::tr("Hide opacity and tint");
    }
    if (type == ActionType::SetUsePerSideOuterGap) {
        return on ? PlacementI18n::tr("Per-side outer gaps") : PlacementI18n::tr("Uniform outer gap");
    }
    if (type == ActionType::SetOverlayShowZoneNumbers) {
        return on ? PlacementI18n::tr("Show zone numbers") : PlacementI18n::tr("Hide zone numbers");
    }
    if (type == ActionType::SetOsdEnabled) {
        // On is a force, not an absence: it shows the popups here even when
        // the global toggles are off, so both phrases name outcomes.
        return on ? PlacementI18n::tr("Show on-screen displays here")
                  : PlacementI18n::tr("Hide on-screen displays here");
    }
    if (type == ActionType::SetDragSelectorEnabled) {
        // On is a force like its OSD sibling: it offers the popup here even
        // when the global selector toggle is off, so both phrases name
        // outcomes.
        return on ? PlacementI18n::tr("Show the drag selector here") : PlacementI18n::tr("Hide the drag selector here");
    }
    if (type == ActionType::OpenTabbed) {
        // Off is not inert: it forces a normal column even where the context
        // default is tabbed, so the off phrase names that outcome.
        return on ? PlacementI18n::tr("Open in a tabbed column") : PlacementI18n::tr("Open in a normal column");
    }
    if (type == ActionType::OpenMaximized) {
        // Off is inert today (there is no context default that maximizes),
        // but the phrase still names the outcome for symmetry with the family.
        return on ? PlacementI18n::tr("Open maximized") : PlacementI18n::tr("Open at the default width");
    }
    // The scrolling behavior toggles. Each off phrase names the OUTCOME, the
    // same discipline the tab-indicator family follows: these override a
    // config value, so switching one off is an instruction rather than an
    // absence.
    if (type == ActionType::SetScrollAlwaysCenterSingleColumn) {
        return on ? PlacementI18n::tr("Center a lone column") : PlacementI18n::tr("Leave a lone column where it sits");
    }
    if (type == ActionType::SetScrollCenterShortColumns) {
        return on ? PlacementI18n::tr("Center short columns")
                  : PlacementI18n::tr("Leave the space at the end of a short column");
    }
    if (type == ActionType::SetScrollRespectMinimumSize) {
        return on ? PlacementI18n::tr("Respect minimum window sizes")
                  : PlacementI18n::tr("Ignore minimum window sizes");
    }
    if (type == ActionType::SetScrollCropStraddlers) {
        return on ? PlacementI18n::tr("Crop columns at the screen edge")
                  : PlacementI18n::tr("Shrink columns to fit at the screen edge");
    }
    if (type == ActionType::SetScrollFocusNewWindows) {
        return on ? PlacementI18n::tr("Focus new windows") : PlacementI18n::tr("Keep focus where it is");
    }
    if (type == ActionType::SetScrollSmartGaps) {
        return on ? PlacementI18n::tr("Drop the outer gaps for a lone column")
                  : PlacementI18n::tr("Keep the outer gaps for a lone column");
    }
    if (type == ActionType::SetScrollFocusFollowsMouse) {
        return on ? PlacementI18n::tr("Focus follows the mouse") : PlacementI18n::tr("Focus stays until you click");
    }
    if (type == ActionType::SetScrollDropSideLinks) {
        return on ? PlacementI18n::tr("Link columns on inner side drop")
                  : PlacementI18n::tr("Create a standalone column on side drop");
    }
    if (type == ActionType::OpenFocused) {
        // Both polarities are live: on forces focus past a focus-new-windows
        // OFF global, off withholds it past an ON one.
        return on ? PlacementI18n::tr("Focus the window when it opens")
                  : PlacementI18n::tr("Keep focus where it was when it opens");
    }
    if (type == ActionType::OpenFullscreen) {
        // Off is a veto, not an absence: it blocks the app's own fullscreen
        // request at open, so the phrase names that outcome.
        return on ? PlacementI18n::tr("Open in fullscreen") : PlacementI18n::tr("Block fullscreen at open");
    }
    // Tab indicator. Each off phrase names an OUTCOME rather than a negation,
    // for the reason OpenTabbed's does: these override a context or config
    // value, so switching one off is an instruction, not an absence.
    if (type == ActionType::SetTabIndicatorEnabled) {
        return on ? PlacementI18n::tr("Show the tab indicator") : PlacementI18n::tr("Hide the tab indicator");
    }
    if (type == ActionType::SetTabIndicatorHideWhenSingleTab) {
        return on ? PlacementI18n::tr("Hide the tab indicator for a single tab")
                  : PlacementI18n::tr("Show the tab indicator for a single tab");
    }
    if (type == ActionType::SetTabIndicatorPlaceWithinColumn) {
        return on ? PlacementI18n::tr("Tab indicator inside the column")
                  : PlacementI18n::tr("Tab indicator beside the column");
    }
    // Tab label style flags. Same outcome-not-negation phrasing, and the off
    // phrases name the plain form rather than saying "not italic", so a rule
    // list reads as an instruction either way.
    if (type == ActionType::SetTabIndicatorFontItalic) {
        return on ? PlacementI18n::tr("Italic tab labels") : PlacementI18n::tr("Upright tab labels");
    }
    if (type == ActionType::SetTabIndicatorFontUnderline) {
        return on ? PlacementI18n::tr("Underlined tab labels") : PlacementI18n::tr("Tab labels without an underline");
    }
    if (type == ActionType::SetTabIndicatorFontStrikeout) {
        return on ? PlacementI18n::tr("Struck-through tab labels")
                  : PlacementI18n::tr("Tab labels without a line through them");
    }
    // Drop indicator, same outcome-not-negation phrasing as the tab family.
    if (type == ActionType::SetDropIndicatorEnabled) {
        return on ? PlacementI18n::tr("Show the drop indicator") : PlacementI18n::tr("Hide the drop indicator");
    }
    return QString();
}

QString actionTypeLabel(const QString& typeWire)
{
    return actionTypeLabelImpl(typeWire);
}

QVariantList actionTypes()
{
    const PhosphorRules::ActionRegistry& registry = PhosphorRules::ActionRegistry::instance();

    struct TypeEntry
    {
        QString type;
        QString categoryLabel;
        int categoryOrder;
        QString domain;
    };
    QList<TypeEntry> entries;
    for (const QString& type : registry.registeredTypes()) {
        const auto desc = registry.descriptor(type);
        // `userAuthorable` defaults true and no descriptor in the tree sets it
        // false today; the filter is the declared opt-out, not dead weight.
        if (!desc.has_value() || !desc->userAuthorable) {
            continue;
        }
        // A host without dynamic workspaces cannot fire a workspace route.
        // A rule that already carries one still loads and summarizes; it
        // just cannot be authored here.
        if (type == ActionType::RouteToWorkspace
            && !PhosphorPlacementControlCore::PlacementControlSession::activeSupportsDynamicWorkspaces()) {
            continue;
        }
        // One descriptor fetch per type feeds the category, the label and the
        // domain below. `descriptor()` returns by value and the copy allocates.
        const PickerCategory acat = actionCategory(type, desc->category);
        const QString domainStr =
            desc->domain == PhosphorRules::ActionDomain::Context ? QStringLiteral("context") : QStringLiteral("window");
        entries.append({type, acat.label, acat.order, domainStr});
    }
    // Sorted only to make this list deterministic across registry iteration
    // orders. RuleVocabularyPicker groups by categoryOrder and sorts rows
    // alphabetically by label. ActionDescriptor::displayOrder is deliberately
    // not consulted here.
    std::sort(entries.begin(), entries.end(), [](const TypeEntry& a, const TypeEntry& b) {
        if (a.categoryOrder != b.categoryOrder) {
            return a.categoryOrder < b.categoryOrder;
        }
        return a.type < b.type;
    });

    QVariantList out;
    for (const TypeEntry& e : entries) {
        QVariantMap entry;
        entry[QStringLiteral("value")] = e.type;
        entry[QStringLiteral("label")] = actionTypeLabelImpl(e.type);
        entry[QStringLiteral("description")] = actionDescription(e.type);
        entry[QStringLiteral("params")] = paramsForActionType(e.type);
        entry[QStringLiteral("category")] = e.categoryLabel;
        entry[QStringLiteral("categoryOrder")] = e.categoryOrder;
        entry[QStringLiteral("domain")] = e.domain;
        // Domain metadata retained for callers that group or separate
        // context-domain and window-domain categories.
        entry[QStringLiteral("categoryGroup")] = e.domain;
        out.append(entry);
    }
    return out;
}

} // namespace PhosphorPlacementSettings::RuleAuthoring
