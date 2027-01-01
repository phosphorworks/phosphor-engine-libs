// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/ConfigPageController.h>

#include <QList>

namespace PhosphorPlacementSettings {

// The data of each page whose settings are a ConfigPage: one entry for each
// setting, with the anchor that the page shows it at, its config key, and the
// anchor of its section. The page controller and the page's key manifest
// (pageOwnedConfigKeys) come from these tables, and the
// page QML binds each setting by the anchor given here.

/// The Editor page (EditorPage.qml): the Editor.* settings.
const QList<PhosphorControl::ConfigEntry>& editorPageEntries();

/// Scrolling > Tabs (ScrollingTabsPage.qml): the Scrolling.TabIndicator
/// settings.
const QList<PhosphorControl::ConfigEntry>& scrollingTabsPageEntries();

/// Appearance > Overlays > Appearance (OverlaysAppearancePage.qml): the
/// colors, the opacity, the border, the labels and the effects of the zone
/// overlay.
const QList<PhosphorControl::ConfigEntry>& overlaysAppearancePageEntries();

/// Appearance > Overlays > Layouts (OverlaysAssignmentsPage.qml): the shader
/// tree of the overlay. It has no row of its own: the overlays part
/// (OverlaysPageController) edits it. The page owns it for the dirty mark,
/// Reset and Discard.
const QList<PhosphorControl::ConfigEntry>& overlaysAssignmentsPageEntries();

/// General (GeneralPage.qml and its OSD card): the layout assignment switch,
/// the on-screen displays and the minimum window size. A row of the host comes
/// from its extension.
const QList<PhosphorControl::ConfigEntry>& generalPageEntries();

/// Shaders (ShadersPage.qml): shader frame rate, audio spectrum and audio
/// analysis settings.
const QList<PhosphorControl::ConfigEntry>& shadersPageEntries();

/// Workspaces (WorkspacesPage.qml): combined Behavior and Named Workspaces
/// entries.
const QList<PhosphorControl::ConfigEntry>& workspacesPageEntries();

/// Workspaces Behavior tab (WorkspacesBehaviorPage.qml): the switch of the
/// feature and the Behavior card. A row of the host comes from its extension.
const QList<PhosphorControl::ConfigEntry>& workspacesBehaviorPageEntries();

/// Workspaces Named tab (NamedWorkspacesPage.qml): the list of named
/// workspaces, one key.
const QList<PhosphorControl::ConfigEntry>& workspacesNamedPageEntries();

/// Shortcuts Workspace section (WorkspacesShortcutsPage.qml): the chords of
/// the workspace verbs, and the focus chord, move chord and target of each
/// quick slot.
const QList<PhosphorControl::ConfigEntry>& workspacesShortcutsPageEntries();

/// Snapping > Overlay (SnappingOverlayBehaviorPage.qml): the triggers, the
/// zone span and the display of the drag overlay.
const QList<PhosphorControl::ConfigEntry>& snappingOverlayBehaviorPageEntries();

/// Snapping > Window (SnappingWindowBehaviorPage.qml): snap assist, window
/// handling and focus.
const QList<PhosphorControl::ConfigEntry>& snappingWindowBehaviorPageEntries();

/// The simple Snapping page (SnappingSimplePage.qml). It shows settings of
/// the Overlay and Window pages, which own their keys.
const QList<PhosphorControl::ConfigEntry>& snappingSimplePageEntries();

/// Tiling > Window (TilingBehaviorPage.qml): the drag triggers, window
/// handling and focus.
const QList<PhosphorControl::ConfigEntry>& tilingBehaviorPageEntries();

/// The simple Tiling page (TilingSimplePage.qml): the rows of the algorithm,
/// with the anchors of Tiling > Algorithm, and the Window handling and the
/// Focus cards, which it shares with Tiling > Window. The page owns no key.
const QList<PhosphorControl::ConfigEntry>& tilingSimplePageEntries();

/// Tiling > Algorithm (TilingAlgorithmPage.qml): the algorithm, its tuning
/// and the shape of a lone window. The Algorithm card is per-monitor: the
/// page QML reads the override of the screen in scope before the global value
/// of each anchor.
const QList<PhosphorControl::ConfigEntry>& tilingAlgorithmPageEntries();

/// Scrolling > Columns (ScrollingColumnsPage.qml): the size and the display
/// of a new column, and the preset lists. The New columns card is
/// per-monitor: the page QML reads the override of the screen in scope before
/// the global value of each anchor.
const QList<PhosphorControl::ConfigEntry>& scrollingColumnsPageEntries();

/// Scrolling > Window (ScrollingWindowPage.qml): the drag triggers, edge
/// auto-scroll, the drop indicator, window handling, the strip direction, and
/// focus and view.
const QList<PhosphorControl::ConfigEntry>& scrollingWindowPageEntries();

/// The simple Scrolling page (ScrollingSimplePage.qml): the global column
/// width (owned by Scrolling > Columns), three settings of the tab indicator
/// (owned by Scrolling > Tabs), and the Window handling, the Strip direction
/// and the Focus and view cards, which it shares with Scrolling > Window. The
/// page owns no key.
const QList<PhosphorControl::ConfigEntry>& scrollingSimplePageEntries();

/// Snapping > Zone Selector (SnappingZoneSelectorPage.qml): the drag popup
/// of the layouts. Its cards are per-monitor: the page QML reads the
/// override of the screen in scope before the global value of each anchor.
const QList<PhosphorControl::ConfigEntry>& snappingZoneSelectorPageEntries();

/// Scrolling > Strip Selector (ScrollingZoneSelectorPage.qml): the drag popup
/// of the strip. It shares the Position and Preview size cards, with the same
/// anchors, with Snapping > Zone Selector.
const QList<PhosphorControl::ConfigEntry>& scrollingZoneSelectorPageEntries();

/// Appearance > Decorations > General (WindowAppearancePage.qml): the window
/// border, the opacity and tint, the title bars, the window filtering and the
/// blur of the decorations, the shared gaps and the decoration performance.
/// The Gaps card is per-monitor: the page QML reads the override of the
/// screen in scope before the global value of each gap anchor.
const QList<PhosphorControl::ConfigEntry>& windowAppearancePageEntries();

/// Animations > General (AnimationsGeneralPage.qml): the switch of the
/// animations, the global motion Profile and the animation window filter. The
/// simple Animations page (AnimationsSimplePage.qml) hosts the same two cards,
/// so it has the same data. The Animations tree keeps the dirty mark, Reset and
/// Discard of these keys (animationGeneralConfigKeys()), not
/// pageOwnedConfigKeys.
const QList<PhosphorControl::ConfigEntry>& animationsGeneralPageEntries();

/// Animations > Windows (AnimationsWindowsPage.qml): no key of its own. A row
/// that the host adds to the page comes from an extension of the host, with
/// its own domain. The Animations tree keeps the dirty mark, Reset and Discard
/// of a key listed here (animationPageConfigKeys()), not pageOwnedConfigKeys.
const QList<PhosphorControl::ConfigEntry>& animationsWindowsPageEntries();

/// Input > Gestures (GesturesPage.qml): global touchpad gesture thresholds
/// and per-mode bindings.
const QList<PhosphorControl::ConfigEntry>& gesturesPageEntries();

} // namespace PhosphorPlacementSettings
