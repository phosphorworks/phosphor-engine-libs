// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// ShortcutManager — the STATIC registration table, split out of
// shortcutmanager.cpp by concern. Only data lives here, one row per
// settings-driven shortcut plus the accessors the manager walks it through.
// Registration lifecycle and the entry build live in shortcutmanager.cpp,
// adhoc binding in shortcutmanager_adhoc.cpp, and the cheatsheet catalog in
// shortcutmanager_catalog.cpp.

#include "runtime/controllers/shortcutmanager_table.h"

#include <PhosphorEngineRuntime/ShortcutManager.h>
#include <PhosphorEngineRuntime/ShortcutManagerIds.h>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>

#include <iterator>

namespace PhosphorEngineRuntime {
namespace ShortcutTable {

namespace {

using namespace ShortcutIds;

// ─── Static shortcut table ──────────────────────────────────────────────────
// One row per settings-driven shortcut. The indexed slot families are absent:
// their getters are array-indexed rather than per-id, so
// ShortcutManager::buildEntries registers them in its own loops.
//
// Adding a shortcut:
//  1. the setting itself, through the add-setting procedure of the app (the
//     ConfigDefaults::xxxShortcut accessor, the schema KeyDef and the
//     Settings::xxxShortcut getter among its touchpoints);
//  2. the id constant in shortcutmanager_ids.h (an on-disk record key, so
//     never renamed afterwards);
//  3. the Q_SIGNAL in shortcutmanager.h, and the daemon connect that acts on
//     it;
//  4. one row here, with workspaceGated set when the action belongs to the
//     dynamic-workspaces family;
//  5. its catalog metadata in shortcutmanager_catalog.cpp (catalogMetaForId),
//     or it lands in the cheatsheet's "Other" group with a warning.
// The signal-emit lambda must be capture-less so it can decay to a function
// pointer for storage in the table.
const StaticEntry kStaticEntries[] = {
    // ─── Dynamic workspaces ────────────────────────────────────────────────
    {kIdWorkspaceFocusUp, &ConfigDefaults::workspaceFocusUpShortcut, &Settings::workspaceFocusUpShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Focus workspace above"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->workspaceFocusRequested(-1);
     },
     true},
    {kIdWorkspaceFocusDown, &ConfigDefaults::workspaceFocusDownShortcut, &Settings::workspaceFocusDownShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Focus workspace below"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->workspaceFocusRequested(1);
     },
     true},
    {kIdWorkspaceMoveWindowUp, &ConfigDefaults::workspaceMoveWindowUpShortcut, &Settings::workspaceMoveWindowUpShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Move window to workspace above"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->workspaceMoveWindowRequested(-1);
     },
     true},
    {kIdWorkspaceMoveWindowDown, &ConfigDefaults::workspaceMoveWindowDownShortcut,
     &Settings::workspaceMoveWindowDownShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Move window to workspace below"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->workspaceMoveWindowRequested(1);
     },
     true},
    {kIdWorkspaceMoveColumnUp, &ConfigDefaults::workspaceMoveColumnUpShortcut, &Settings::workspaceMoveColumnUpShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Move column to workspace above"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->workspaceMoveColumnRequested(-1);
     },
     true},
    {kIdWorkspaceMoveColumnDown, &ConfigDefaults::workspaceMoveColumnDownShortcut,
     &Settings::workspaceMoveColumnDownShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Move column to workspace below"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->workspaceMoveColumnRequested(1);
     },
     true},
    {kIdWorkspaceReorderUp, &ConfigDefaults::workspaceReorderUpShortcut, &Settings::workspaceReorderUpShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Move workspace up"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->workspaceReorderRequested(-1);
     },
     true},
    {kIdWorkspaceReorderDown, &ConfigDefaults::workspaceReorderDownShortcut, &Settings::workspaceReorderDownShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Move workspace down"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->workspaceReorderRequested(1);
     },
     true},
    {kIdWorkspaceMoveToMonitorLeft, &ConfigDefaults::workspaceMoveToMonitorLeftShortcut,
     &Settings::workspaceMoveToMonitorLeftShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Move workspace to monitor on the left"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->workspaceMoveToMonitorRequested(NavigationDirection::Left);
     },
     true},
    {kIdWorkspaceMoveToMonitorRight, &ConfigDefaults::workspaceMoveToMonitorRightShortcut,
     &Settings::workspaceMoveToMonitorRightShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Move workspace to monitor on the right"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->workspaceMoveToMonitorRequested(NavigationDirection::Right);
     },
     true},
    // ─── Core ──────────────────────────────────────────────────────────────
    {kIdOpenEditor, &ConfigDefaults::openEditorShortcut, &Settings::openEditorShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Open zone editor"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->openEditorRequested();
     }},
    {kIdOpenSettings, &ConfigDefaults::openSettingsShortcut, &Settings::openSettingsShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Open settings"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->openSettingsRequested();
     }},
    {kIdPreviousLayout, &ConfigDefaults::previousLayoutShortcut, &Settings::previousLayoutShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Previous layout"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->previousLayoutRequested();
     }},
    {kIdNextLayout, &ConfigDefaults::nextLayoutShortcut, &Settings::nextLayoutShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Next layout"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->nextLayoutRequested();
     }},

    // ─── Move window ───────────────────────────────────────────────────────
    {kIdMoveWindowLeft, &ConfigDefaults::moveWindowLeftShortcut, &Settings::moveWindowLeftShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Move window left"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->moveWindowRequested(NavigationDirection::Left);
     }},
    {kIdMoveWindowRight, &ConfigDefaults::moveWindowRightShortcut, &Settings::moveWindowRightShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Move window right"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->moveWindowRequested(NavigationDirection::Right);
     }},
    {kIdMoveWindowUp, &ConfigDefaults::moveWindowUpShortcut, &Settings::moveWindowUpShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Move window up"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->moveWindowRequested(NavigationDirection::Up);
     }},
    {kIdMoveWindowDown, &ConfigDefaults::moveWindowDownShortcut, &Settings::moveWindowDownShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Move window down"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->moveWindowRequested(NavigationDirection::Down);
     }},

    // ─── Span window (grow/shrink the zone span) ───────────────────────────
    {kIdSpanWindowLeft, &ConfigDefaults::spanWindowLeftShortcut, &Settings::spanWindowLeftShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Span window left"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->spanWindowRequested(NavigationDirection::Left);
     }},
    {kIdSpanWindowRight, &ConfigDefaults::spanWindowRightShortcut, &Settings::spanWindowRightShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Span window right"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->spanWindowRequested(NavigationDirection::Right);
     }},
    {kIdSpanWindowUp, &ConfigDefaults::spanWindowUpShortcut, &Settings::spanWindowUpShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Span window up"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->spanWindowRequested(NavigationDirection::Up);
     }},
    {kIdSpanWindowDown, &ConfigDefaults::spanWindowDownShortcut, &Settings::spanWindowDownShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Span window down"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->spanWindowRequested(NavigationDirection::Down);
     }},

    // ─── Focus zone ────────────────────────────────────────────────────────
    {kIdFocusZoneLeft, &ConfigDefaults::focusZoneLeftShortcut, &Settings::focusZoneLeftShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Focus zone left"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->focusZoneRequested(NavigationDirection::Left);
     }},
    {kIdFocusZoneRight, &ConfigDefaults::focusZoneRightShortcut, &Settings::focusZoneRightShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Focus zone right"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->focusZoneRequested(NavigationDirection::Right);
     }},
    {kIdFocusZoneUp, &ConfigDefaults::focusZoneUpShortcut, &Settings::focusZoneUpShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Focus zone up"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->focusZoneRequested(NavigationDirection::Up);
     }},
    {kIdFocusZoneDown, &ConfigDefaults::focusZoneDownShortcut, &Settings::focusZoneDownShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Focus zone down"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->focusZoneRequested(NavigationDirection::Down);
     }},

    // ─── Non-directional navigation ────────────────────────────────────────
    {kIdPushToEmptyZone, &ConfigDefaults::pushToEmptyZoneShortcut, &Settings::pushToEmptyZoneShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Move window to empty zone"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->pushToEmptyZoneRequested();
     }},
    {kIdRestoreWindowSize, &ConfigDefaults::restoreWindowSizeShortcut, &Settings::restoreWindowSizeShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Restore window size"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->restoreWindowSizeRequested();
     }},
    {kIdToggleWindowFloat, &ConfigDefaults::toggleWindowFloatShortcut, &Settings::toggleWindowFloatShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Toggle window floating"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->toggleWindowFloatRequested();
     }},
    {kIdSwitchFocusFloatTiling, &ConfigDefaults::switchFocusFloatTilingShortcut,
     &Settings::switchFocusFloatTilingShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Switch focus between floating and placed windows"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->switchFocusFloatTilingRequested();
     }},

    // ─── Swap window ───────────────────────────────────────────────────────
    {kIdSwapWindowLeft, &ConfigDefaults::swapWindowLeftShortcut, &Settings::swapWindowLeftShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Swap window left"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->swapWindowRequested(NavigationDirection::Left);
     }},
    {kIdSwapWindowRight, &ConfigDefaults::swapWindowRightShortcut, &Settings::swapWindowRightShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Swap window right"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->swapWindowRequested(NavigationDirection::Right);
     }},
    {kIdSwapWindowUp, &ConfigDefaults::swapWindowUpShortcut, &Settings::swapWindowUpShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Swap window up"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->swapWindowRequested(NavigationDirection::Up);
     }},
    {kIdSwapWindowDown, &ConfigDefaults::swapWindowDownShortcut, &Settings::swapWindowDownShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Swap window down"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->swapWindowRequested(NavigationDirection::Down);
     }},

    // ─── Swap virtual screen ───────────────────────────────────────────────
    {kIdSwapVirtualScreenLeft, &ConfigDefaults::swapVirtualScreenLeftShortcut, &Settings::swapVirtualScreenLeftShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Swap virtual screen left"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->swapVirtualScreenRequested(NavigationDirection::Left);
     }},
    {kIdSwapVirtualScreenRight, &ConfigDefaults::swapVirtualScreenRightShortcut,
     &Settings::swapVirtualScreenRightShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Swap virtual screen right"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->swapVirtualScreenRequested(NavigationDirection::Right);
     }},
    {kIdSwapVirtualScreenUp, &ConfigDefaults::swapVirtualScreenUpShortcut, &Settings::swapVirtualScreenUpShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Swap virtual screen up"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->swapVirtualScreenRequested(NavigationDirection::Up);
     }},
    {kIdSwapVirtualScreenDown, &ConfigDefaults::swapVirtualScreenDownShortcut, &Settings::swapVirtualScreenDownShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Swap virtual screen down"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->swapVirtualScreenRequested(NavigationDirection::Down);
     }},

    // ─── Rotate virtual screens ────────────────────────────────────────────
    {kIdRotateVirtualScreensCW, &ConfigDefaults::rotateVirtualScreensClockwiseShortcut,
     &Settings::rotateVirtualScreensClockwiseShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Rotate virtual screens clockwise"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->rotateVirtualScreensRequested(true);
     }},
    {kIdRotateVirtualScreensCCW, &ConfigDefaults::rotateVirtualScreensCounterclockwiseShortcut,
     &Settings::rotateVirtualScreensCounterclockwiseShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Rotate virtual screens counterclockwise"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->rotateVirtualScreensRequested(false);
     }},

    // ─── Rotate windows ────────────────────────────────────────────────────
    {kIdRotateWindowsCW, &ConfigDefaults::rotateWindowsClockwiseShortcut, &Settings::rotateWindowsClockwiseShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Rotate windows clockwise"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->rotateWindowsRequested(true);
     }},
    {kIdRotateWindowsCCW, &ConfigDefaults::rotateWindowsCounterclockwiseShortcut,
     &Settings::rotateWindowsCounterclockwiseShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Rotate windows counterclockwise"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->rotateWindowsRequested(false);
     }},

    // ─── Cycle window in zone ──────────────────────────────────────────────
    {kIdCycleWindowForward, &ConfigDefaults::cycleWindowForwardShortcut, &Settings::cycleWindowForwardShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Cycle window forward in zone"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->cycleWindowsInZoneRequested(true);
     }},
    {kIdCycleWindowBackward, &ConfigDefaults::cycleWindowBackwardShortcut, &Settings::cycleWindowBackwardShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Cycle window backward in zone"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->cycleWindowsInZoneRequested(false);
     }},

    // ─── Misc layout ops ───────────────────────────────────────────────────
    {kIdResnapToNewLayout, &ConfigDefaults::resnapToNewLayoutShortcut, &Settings::resnapToNewLayoutShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Reapply layout to windows"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->resnapToNewLayoutRequested();
     }},
    {kIdSnapAllWindows, &ConfigDefaults::snapAllWindowsShortcut, &Settings::snapAllWindowsShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Snap all windows to zones"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->snapAllWindowsRequested();
     }},
    {kIdLayoutPicker, &ConfigDefaults::layoutPickerShortcut, &Settings::layoutPickerShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Open layout picker"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->layoutPickerRequested();
     }},
    {kIdToggleLayoutLock, &ConfigDefaults::toggleLayoutLockShortcut, &Settings::toggleLayoutLockShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Toggle layout lock"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->toggleLayoutLockRequested();
     }},

    // ─── Autotile ──────────────────────────────────────────────────────────
    // Label says "cycle", not "toggle": since scrolling became a first-class
    // mode this walks Snapping → Tiling → Scrolling, skipping disabled
    // modes. The id stays toggle_autotile so existing kglobalshortcutsrc
    // bindings survive.
    {kIdToggleAutotile, &ConfigDefaults::autotileToggleShortcut, &Settings::autotileToggleShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Cycle placement mode"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->toggleAutotileRequested();
     }},
    {kIdFocusMaster, &ConfigDefaults::autotileFocusMasterShortcut, &Settings::autotileFocusMasterShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Focus master window"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->focusMasterRequested();
     }},
    {kIdSwapMaster, &ConfigDefaults::autotileSwapMasterShortcut, &Settings::autotileSwapMasterShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Swap with master"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->swapWithMasterRequested();
     }},
    {kIdIncreaseMasterRatio, &ConfigDefaults::autotileIncMasterRatioShortcut, &Settings::autotileIncMasterRatioShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Increase master ratio"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->increaseMasterRatioRequested();
     }},
    {kIdDecreaseMasterRatio, &ConfigDefaults::autotileDecMasterRatioShortcut, &Settings::autotileDecMasterRatioShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Decrease master ratio"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->decreaseMasterRatioRequested();
     }},
    {kIdIncreaseMasterCount, &ConfigDefaults::autotileIncMasterCountShortcut, &Settings::autotileIncMasterCountShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Increase master count"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->increaseMasterCountRequested();
     }},
    {kIdDecreaseMasterCount, &ConfigDefaults::autotileDecMasterCountShortcut, &Settings::autotileDecMasterCountShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Decrease master count"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->decreaseMasterCountRequested();
     }},
    // Mode-neutral since the scrolling arm landed (the catalog tags it
    // "managed"); it stays in this block because its config key and
    // accessor are still the autotile ones, which existing bindings name.
    {kIdRetile, &ConfigDefaults::autotileRetileShortcut, &Settings::autotileRetileShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Retile windows"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->retileRequested();
     }},

    // ─── Scrolling columns ─────────────────────────────────────────────────
    {kIdScrollFocusColumnFirst, &ConfigDefaults::scrollingFocusColumnFirstShortcut,
     &Settings::scrollingFocusColumnFirstShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Focus first column"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollFocusColumnEndRequested(false);
     }},
    {kIdScrollFocusColumnLast, &ConfigDefaults::scrollingFocusColumnLastShortcut,
     &Settings::scrollingFocusColumnLastShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Focus last column"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollFocusColumnEndRequested(true);
     }},
    {kIdScrollMoveColumnToFirst, &ConfigDefaults::scrollingMoveColumnToFirstShortcut,
     &Settings::scrollingMoveColumnToFirstShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Move column to start"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollMoveColumnToEndRequested(false);
     }},
    {kIdScrollMoveColumnToLast, &ConfigDefaults::scrollingMoveColumnToLastShortcut,
     &Settings::scrollingMoveColumnToLastShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Move column to end"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollMoveColumnToEndRequested(true);
     }},
    {kIdScrollConsumeWindow, &ConfigDefaults::scrollingConsumeWindowShortcut,
     &Settings::scrollingConsumeWindowShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Consume window into column"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollConsumeWindowRequested();
     }},
    {kIdScrollExpelWindow, &ConfigDefaults::scrollingExpelWindowShortcut, &Settings::scrollingExpelWindowShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Expel window from column"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollExpelWindowRequested();
     }},
    {kIdScrollConsumeOrExpelLeft, &ConfigDefaults::scrollingConsumeOrExpelLeftShortcut,
     &Settings::scrollingConsumeOrExpelLeftShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Consume or expel toward the strip start"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollConsumeOrExpelRequested(-1);
     }},
    {kIdScrollConsumeOrExpelRight, &ConfigDefaults::scrollingConsumeOrExpelRightShortcut,
     &Settings::scrollingConsumeOrExpelRightShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Consume or expel toward the strip end"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollConsumeOrExpelRequested(1);
     }},
    {kIdScrollCenterColumn, &ConfigDefaults::scrollingCenterColumnShortcut, &Settings::scrollingCenterColumnShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Center column"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollCenterColumnRequested();
     }},
    {kIdScrollToggleColumnTabbed, &ConfigDefaults::scrollingToggleColumnTabbedShortcut,
     &Settings::scrollingToggleColumnTabbedShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Toggle tabbed column"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollToggleColumnTabbedRequested();
     }},
    // POLARITY CONTRACT: -1 walks toward the first tab and +1 toward the
    // last, matching the delta the engine's cycleTab takes. Swapping these
    // compiles clean and only shows up as a backwards chord in the field.
    {kIdScrollCycleTab, &ConfigDefaults::scrollingCycleTabShortcut, &Settings::scrollingCycleTabShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Next tab in column"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollCycleTabRequested(1);
     }},
    {kIdScrollCycleTabBack, &ConfigDefaults::scrollingCycleTabBackShortcut, &Settings::scrollingCycleTabBackShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Previous tab in column"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollCycleTabRequested(-1);
     }},
    {kIdScrollToggleWindowedFullscreen, &ConfigDefaults::scrollingToggleWindowedFullscreenShortcut,
     &Settings::scrollingToggleWindowedFullscreenShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Toggle windowed fullscreen"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollToggleWindowedFullscreenRequested();
     }},
    {kIdScrollCycleColumnWidth, &ConfigDefaults::scrollingCycleColumnWidthShortcut,
     &Settings::scrollingCycleColumnWidthShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Cycle column width preset"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollCycleColumnWidthRequested(1);
     }},
    {kIdScrollCycleColumnWidthBack, &ConfigDefaults::scrollingCycleColumnWidthBackShortcut,
     &Settings::scrollingCycleColumnWidthBackShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Cycle column width preset back"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollCycleColumnWidthRequested(-1);
     }},
    {kIdScrollIncreaseColumnWidth, &ConfigDefaults::scrollingIncreaseColumnWidthShortcut,
     &Settings::scrollingIncreaseColumnWidthShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Increase column width"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollAdjustColumnWidthRequested(sm->scrollColumnWidthStepPercent());
     }},
    {kIdScrollDecreaseColumnWidth, &ConfigDefaults::scrollingDecreaseColumnWidthShortcut,
     &Settings::scrollingDecreaseColumnWidthShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Decrease column width"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollAdjustColumnWidthRequested(-sm->scrollColumnWidthStepPercent());
     }},
    {kIdScrollMaximizeColumn, &ConfigDefaults::scrollingMaximizeColumnShortcut,
     &Settings::scrollingMaximizeColumnShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Maximize column"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollMaximizeColumnRequested();
     }},
    {kIdScrollMaximizeToEdges, &ConfigDefaults::scrollingMaximizeToEdgesShortcut,
     &Settings::scrollingMaximizeToEdgesShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Maximize to screen edges"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollMaximizeToEdgesRequested();
     }},
    // "Grow into empty space", not "expand to available width": the old
    // wording was indistinguishable from Maximize Column in the System
    // Settings list. This one names what the op actually does — claim the
    // visible leftover space without touching other columns.
    {kIdScrollExpandColumn, &ConfigDefaults::scrollingExpandColumnShortcut, &Settings::scrollingExpandColumnShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Grow column into empty space"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollExpandColumnRequested();
     }},
    {kIdScrollCycleWindowHeight, &ConfigDefaults::scrollingCycleWindowHeightShortcut,
     &Settings::scrollingCycleWindowHeightShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Cycle window height preset"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollCycleWindowHeightRequested(1);
     }},
    {kIdScrollCycleWindowHeightBack, &ConfigDefaults::scrollingCycleWindowHeightBackShortcut,
     &Settings::scrollingCycleWindowHeightBackShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Cycle window height preset back"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollCycleWindowHeightRequested(-1);
     }},
    {kIdScrollIncreaseWindowHeight, &ConfigDefaults::scrollingIncreaseWindowHeightShortcut,
     &Settings::scrollingIncreaseWindowHeightShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Increase window height"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollAdjustWindowHeightRequested(sm->scrollWindowHeightStepPercent());
     }},
    {kIdScrollDecreaseWindowHeight, &ConfigDefaults::scrollingDecreaseWindowHeightShortcut,
     &Settings::scrollingDecreaseWindowHeightShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Decrease window height"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollAdjustWindowHeightRequested(-sm->scrollWindowHeightStepPercent());
     }},
    {kIdScrollMaximizeWindowHeight, &ConfigDefaults::scrollingMaximizeWindowHeightShortcut,
     &Settings::scrollingMaximizeWindowHeightShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Maximize window height"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollMaximizeWindowHeightRequested();
     }},
    // "Grow window into empty space", the wording its width twin settled on
    // (see kIdScrollExpandColumn): it names what the op does rather than
    // reading as another spelling of Maximize Window Height.
    {kIdScrollExpandWindow, &ConfigDefaults::scrollingExpandWindowShortcut, &Settings::scrollingExpandWindowShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Grow window into empty space"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollExpandWindowRequested();
     }},
    {kIdScrollCenterVisibleColumns, &ConfigDefaults::scrollingCenterVisibleColumnsShortcut,
     &Settings::scrollingCenterVisibleColumnsShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Center visible columns"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollCenterVisibleColumnsRequested();
     }},
    {kIdScrollFocusWindowTop, &ConfigDefaults::scrollingFocusWindowTopShortcut,
     &Settings::scrollingFocusWindowTopShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Focus first window in column"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollFocusWindowEndRequested(false);
     }},
    {kIdScrollFocusWindowBottom, &ConfigDefaults::scrollingFocusWindowBottomShortcut,
     &Settings::scrollingFocusWindowBottomShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Focus last window in column"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollFocusWindowEndRequested(true);
     }},
    {kIdScrollFocusColumnLeft, &ConfigDefaults::scrollingFocusColumnLeftShortcut,
     &Settings::scrollingFocusColumnLeftShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Focus previous column, stopping at the edge"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollFocusColumnPlainRequested(-1);
     }},
    {kIdScrollFocusColumnRight, &ConfigDefaults::scrollingFocusColumnRightShortcut,
     &Settings::scrollingFocusColumnRightShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Focus next column, stopping at the edge"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollFocusColumnPlainRequested(1);
     }},
    {kIdScrollFocusColumnLeftOrLast, &ConfigDefaults::scrollingFocusColumnLeftOrLastShortcut,
     &Settings::scrollingFocusColumnLeftOrLastShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Focus previous column, wrapping"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollFocusColumnWrapRequested(-1);
     }},
    {kIdScrollFocusColumnRightOrFirst, &ConfigDefaults::scrollingFocusColumnRightOrFirstShortcut,
     &Settings::scrollingFocusColumnRightOrFirstShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Focus next column, wrapping"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollFocusColumnWrapRequested(1);
     }},
    {kIdScrollMoveToFloating, &ConfigDefaults::scrollingMoveToFloatingShortcut,
     &Settings::scrollingMoveToFloatingShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Move window to floating"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollMoveToFloatRequested(true);
     }},
    {kIdScrollMoveToTiling, &ConfigDefaults::scrollingMoveToTilingShortcut, &Settings::scrollingMoveToTilingShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Move window to tiled"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollMoveToFloatRequested(false);
     }},
    // A literal 100: one viewport is one viewport, and a percent setting with
    // a single meaningful value would be a setting for nothing. The STEP pan
    // has no keyboard row — it is the wheel's (Meta+Shift+wheel, registered
    // by the KWin effect and reading the view scroll step through the
    // ScrollingService's provider), for the same reason Meta+wheel's column
    // focus has no keyboard twin.
    {kIdScrollViewPageBack, &ConfigDefaults::scrollingViewPageBackShortcut, &Settings::scrollingViewPageBackShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Scroll view back a page"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollViewRequested(-100);
     }},
    {kIdScrollViewPageForward, &ConfigDefaults::scrollingViewPageForwardShortcut,
     &Settings::scrollingViewPageForwardShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Scroll view forward a page"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollViewRequested(100);
     }},
    {kIdScrollEqualizeColumnWidths, &ConfigDefaults::scrollingEqualizeColumnWidthsShortcut,
     &Settings::scrollingEqualizeColumnWidthsShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Equalize column widths"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollEqualizeColumnWidthsRequested();
     }},
    {kIdScrollMinimizeColumnWidth, &ConfigDefaults::scrollingMinimizeColumnWidthShortcut,
     &Settings::scrollingMinimizeColumnWidthShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Minimize column width"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollMinimizeColumnWidthRequested();
     }},
    {kIdScrollEqualizeWindowHeights, &ConfigDefaults::scrollingEqualizeWindowHeightsShortcut,
     &Settings::scrollingEqualizeWindowHeightsShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Equalize window heights"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollEqualizeWindowHeightsRequested();
     }},
    {kIdScrollMinimizeWindowHeight, &ConfigDefaults::scrollingMinimizeWindowHeightShortcut,
     &Settings::scrollingMinimizeWindowHeightShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Minimize window height"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollMinimizeWindowHeightRequested();
     }},
    {kIdScrollLinkColumnPrevious, &ConfigDefaults::scrollingLinkColumnPreviousShortcut,
     &Settings::scrollingLinkColumnPreviousShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Link with previous column"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollLinkColumnRequested(-1);
     }},
    {kIdScrollLinkColumnNext, &ConfigDefaults::scrollingLinkColumnNextShortcut,
     &Settings::scrollingLinkColumnNextShortcut, QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Link with next column"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollLinkColumnRequested(1);
     }},
    {kIdScrollUnlinkColumn, &ConfigDefaults::scrollingUnlinkColumnShortcut, &Settings::scrollingUnlinkColumnShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Leave linked column group"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollUnlinkColumnRequested();
     }},
    {kIdScrollDissolveColumnGroup, &ConfigDefaults::scrollingDissolveColumnGroupShortcut,
     &Settings::scrollingDissolveColumnGroupShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Dissolve linked column group"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollDissolveColumnGroupRequested();
     }},
    {kIdScrollEqualizeGroupColumnWidths, &ConfigDefaults::scrollingEqualizeGroupColumnWidthsShortcut,
     &Settings::scrollingEqualizeGroupColumnWidthsShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Equalize linked column widths"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->scrollEqualizeGroupColumnWidthsRequested();
     }},

    // ─── Cheatsheet ────────────────────────────────────────────────────────
    {kIdToggleCheatsheet, &ConfigDefaults::toggleCheatsheetShortcut, &Settings::toggleCheatsheetShortcut,
     QT_TRANSLATE_NOOP("PhosphorEngineRuntime", "Open shortcut cheatsheet"),
     [](ShortcutManager* sm) {
         Q_EMIT sm->toggleCheatsheetRequested();
     }},
};

} // namespace

const StaticEntry* staticEntries()
{
    return kStaticEntries;
}

std::size_t staticEntryCount()
{
    return std::size(kStaticEntries);
}

} // namespace ShortcutTable
} // namespace PhosphorEngineRuntime
