// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import "../../js/MenuInsert.js" as MenuInsert
import org.phosphor.placementsettings

/**
 * @brief Context menu for a layout / autotile-algorithm card.
 *
 * LayoutMenus makes one for each window, outside any Loader, because Qt 6
 * can crash when a Loader destroys a Menu with its popup chain. The layout
 * pages call `showForLayout(layout)` and connect to the delete and export
 * signals.
 *
 * The aspect-ratio submenu is declared as a property value (not a child)
 * so QtQuick.Controls doesn't auto-append it as a static submenu item;
 * showForLayout() inserts / removes it imperatively per layout kind.
 */
Menu {
    id: layoutContextMenu

    // ── Wiring from LayoutMenus ─────────────────────────────────────
    /// The LayoutLibrary: the layout / algorithm / template actions
    /// (edit, duplicate, aspect ratio…).
    required property QtObject library
    /// The per-monitor scope: its `screens` fill the "Edit on screen" items.
    required property QtObject scope
    /// The EditActions slice: an external edit of a page's settings (the
    /// layout and algorithm defaults) is attributed to that page.
    required property QtObject edits
    /// The settings of the session. The default layout and algorithm and the
    /// auto-assign flags are there.
    property var appSettings: PlacementContext.settings
    /// The localized label of each aspect-ratio key. A binding, so a change
    /// of the language reaches the menu.
    property var aspectRatioLabels: AspectRatioLabels.labels

    property var layout: null

    // While the menu is open, the window does not step to another page
    // under it.
    onVisibleChanged: PlacementWindow.holdHistoryInput(layoutContextMenu.parent, layoutContextMenu, visible)
    Component.onDestruction: PlacementWindow.holdHistoryInput(layoutContextMenu.parent, layoutContextMenu, false)
    /// Tracks the kind (`"snap"` / `"autotile"` / `"none"`) the
    /// aspect-ratio submenu was last reconciled to. Scrolling templates
    /// map onto `"autotile"` here: neither carries zones, so both want
    /// the submenu taken away, and no third state buys anything.
    /// showForLayout
    /// only mutates the menu when the current layout's kind
    /// differs from this state — Qt 6's removeMenu() DESTROYS the
    /// Menu itself (docs: "Removes and destroys the specified
    /// menu"), not just its auto-generated MenuItem placeholder,
    /// which is why the autotile branch uses takeMenu() (transfers
    /// ownership to the caller, keeping aspectRatioSubMenu alive
    /// for the next snap-layout show). Doing the dance on every
    /// show would also churn the popup chain needlessly.
    property string _aspectRatioMenuKind: "none"
    // Boolean-coerced: `layout` is untyped `var` and defaults to null, and the
    // `&&` chain yields the first falsy operand rather than `false`. Wrapped
    // rather than leaning on QML's null-to-false coercion, because the same
    // shape is documented elsewhere in this tree as a "Cannot assign
    // [undefined] to bool" hazard.
    readonly property bool isAutotile: Boolean(layout && layout.isAutotile === true)
    readonly property bool isTemplate: Boolean(layout && layout.isScrollingTemplate === true)
    readonly property string layoutId: layout ? (layout.id || "") : ""
    // The reserved no-layout / no-algorithm word (PhosphorZones::NoSnappingLayout
    // and NoTilingAlgorithm, which share one spelling). Named here because the
    // Clear Default handler below WRITES it — of the QML sites that hardcode the
    // literal, the write sites are the ones a respelling would corrupt rather
    // than merely mis-render, so they should be the easiest to find. The
    // constants' own doc block carries the full list of QML sites.
    readonly property string noLayoutToken: "none"
    // Cache the aspect-ratio options + screen list rather than
    // re-deriving them on every binding read. The Instantiator
    // delegate models below depend on these — re-evaluation on
    // each popup() round was tearing down and rebuilding every
    // delegate, which is precisely the Qt6 SIGSEGV class the
    // header comment warns about. The bindings still react to
    // `scope.screensChanged` so multi-monitor
    // hotplug is handled.
    // Named-key object form so the Instantiator delegate below can refer
    // to `modelData.key` / `modelData.label` / `modelData.index`
    // instead of positional `modelData[0]` / `[1]` / `[2]` — a future
    // edit that adds a field to one entry won't silently shift index
    // meanings on the others.
    // The `aspectRatioLabels` read is guarded, so the model stays sane if the
    // map is not there yet.
    readonly property var _aspectRatioOptions: {
        const labels = layoutContextMenu.aspectRatioLabels || {};
        return [
            {
                "key": "any",
                "label": labels["any"],
                "index": 0
            },
            {
                "key": "standard",
                "label": labels["standard"],
                "index": 1
            },
            {
                "key": "ultrawide",
                "label": labels["ultrawide"],
                "index": 2
            },
            {
                "key": "super-ultrawide",
                "label": labels["super-ultrawide"],
                "index": 3
            },
            {
                "key": "portrait",
                "label": labels["portrait"],
                "index": 4
            }
        ];
    }
    // Memoized screens snapshot, held only when there is more than one screen
    // (the multi-screen menu items appear in that case alone). The binding
    // tracks scope.screens directly, so a screensChanged emit
    // (daemon-driven hot-plug, a late-arriving D-Bus reply) refreshes it with
    // no Connections + imperative seed, and it does not re-run on each popup()
    // or on every `.length` read.
    // The `scope` deref is guarded, so the binding is safe before the
    // property is set.
    readonly property var _cachedScreens: {
        const s = layoutContextMenu.scope ? (layoutContextMenu.scope.screens || []) : [];
        return s.length > 1 ? s : [];
    }

    // Aspect-ratio submenu (added/removed imperatively by showForLayout).
    // Declared as a property VALUE rather than a child object — a Menu
    // declared as a direct child of a Menu is auto-appended as a static
    // submenu item, which would defeat the imperative reconciliation.
    // Referenced by id below; the holder property only anchors ownership.
    // Empty `enter` / `exit` transitions are the `finalizeExitTransition`
    // hardening pattern (mirrors the editor's metadata-preset menu):
    // synchronous close avoids the QQmlData::destroyed race Qt 6's
    // animated Menu teardown can otherwise hit.
    readonly property Menu _aspectRatioSubMenuHolder: Menu {
        id: aspectRatioSubMenu

        title: PlacementI18n.i18n("Aspect Ratio")
        icon.name: "view-fullscreen"

        Instantiator {
            id: aspectRatioItemInstantiator

            model: layoutContextMenu._aspectRatioOptions
            // Items can finish out of order when the menu is built
            // asynchronously (see MenuInsert.js).
            onObjectAdded: function (index, object) {
                MenuInsert.insertInOrder(aspectRatioSubMenu, aspectRatioItemInstantiator, index, object, null);
            }
            onObjectRemoved: function (index, object) {
                MenuInsert.remove(aspectRatioSubMenu, object);
            }

            delegate: ItemDelegate {
                required property var modelData
                readonly property string _arKey: (modelData && modelData.key) ? modelData.key : ""
                readonly property int _arIndex: (modelData && modelData.index !== undefined) ? modelData.index : 0
                readonly property bool isSelected: {
                    var current = (layoutContextMenu.layout && layoutContextMenu.layout.aspectRatioClass) || "any";
                    return _arKey === current;
                }

                text: (modelData && modelData.label) ? modelData.label : ""
                icon.name: isSelected ? "checkmark" : ""
                onClicked: {
                    // SIGSEGV-avoidance — see the matching pattern in
                    // the per-screen edit MenuItem above. The submenu's
                    // visible-toggle + the layoutContextMenu close +
                    // the controller call all need to run AFTER the
                    // click event unwinds, otherwise the submenu
                    // dismissal can deref the click target's parent
                    // chain mid-event.
                    var layoutId = layoutContextMenu.layoutId;
                    var idx = _arIndex;
                    Qt.callLater(function () {
                        aspectRatioSubMenu.visible = false;
                        layoutContextMenu.visible = false;
                        layoutContextMenu.library.setAspectRatio(layoutId, idx);
                    });
                }
            }
        }

        enter: Transition {}

        exit: Transition {}
    }

    signal deleteRequested(var layout)
    /// Carries the card kind so the page routes to the template export
    /// dialog without having to infer it from its own view mode.
    signal exportRequested(string layoutId, bool isTemplateExport)

    function showForLayout(nextLayout) {
        layoutContextMenu.layout = nextLayout;
        var wantKind = (layoutContextMenu.isAutotile || layoutContextMenu.isTemplate) ? "autotile" : "snap";
        if (wantKind !== layoutContextMenu._aspectRatioMenuKind) {
            // The menu can still be visible here, closing, when a second card
            // is right-clicked, so the change keeps its current item.
            MenuInsert.keepCurrent(layoutContextMenu, function () {
                layoutContextMenu._reconcileAspectRatioMenu(wantKind);
            });
            layoutContextMenu._aspectRatioMenuKind = wantKind;
        }
        layoutContextMenu.popup();
    }

    // Inserts or takes the aspect-ratio submenu for the kind of layout.
    function _reconcileAspectRatioMenu(wantKind) {
        if (wantKind === "snap") {
            var markerIdx = MenuInsert.indexIn(layoutContextMenu, aspectRatioMarker);
            if (markerIdx >= 0)
                layoutContextMenu.insertMenu(markerIdx + 1, aspectRatioSubMenu);
            else
                layoutContextMenu.addMenu(aspectRatioSubMenu);
            return;
        }
        // takeMenu(), NOT removeMenu(): removeMenu destroys the
        // Menu, so the next snap-layout show would insert null and
        // the submenu would be gone for good. takeMenu transfers
        // ownership back to us and keeps aspectRatioSubMenu alive.
        for (var m = 0; m < layoutContextMenu.count; m++) {
            if (layoutContextMenu.menuAt(m) === aspectRatioSubMenu) {
                layoutContextMenu.takeMenu(m);
                break;
            }
        }
    }

    MenuItem {
        id: editMenuItem

        text: PlacementI18n.i18n("Edit")
        icon.name: "document-edit"
        // Both arms route straight to the controller: a template card's Edit
        // launches the editor process in template mode, so the page-owned
        // signal hop the old in-process dialog needed is gone.
        onTriggered: {
            if (layoutContextMenu.isTemplate)
                layoutContextMenu.library.editTemplate(layoutContextMenu.layoutId);
            else
                layoutContextMenu.library.editLayout(layoutContextMenu.layoutId);
        }
    }

    Instantiator {
        id: screenItemInstantiator

        // The model stays the STABLE cached screen list: folding isTemplate
        // into it would destroy and recreate every delegate (via
        // removeItem, which also destroys) on each template-to-layout kind
        // switch — the churn class the header comment warns about. Template
        // cards hide the entries declaratively instead (with an explicit
        // height collapse, belt and braces against the Menu keeping a slot
        // for an invisible item).
        model: layoutContextMenu._cachedScreens
        // The per-screen items go after Edit, in the order of the screens,
        // also when the menu is built asynchronously (see MenuInsert.js).
        onObjectAdded: function (index, object) {
            MenuInsert.insertInOrder(layoutContextMenu, screenItemInstantiator, index, object, editMenuItem);
        }
        onObjectRemoved: function (index, object) {
            MenuInsert.remove(layoutContextMenu, object);
        }

        delegate: ItemDelegate {
            required property var modelData
            readonly property string _screenName: (modelData && modelData.name) ? modelData.name : ""

            // Per-screen entries make no sense for a template: the editor's
            // template mode is screen-agnostic (openEditorForScrollingTemplate
            // takes no screen argument; the strip opens under the cursor).
            visible: !layoutContextMenu.isTemplate
            // Not `visible ? implicitHeight : 0`: removeItem() takes the item
            // out of the menu, which makes it invisible, and a height that
            // reads `visible` then loops while the menu lays out.
            height: layoutContextMenu.isTemplate ? 0 : implicitHeight
            text: PlacementI18n.i18n("Edit on %1", (modelData && modelData.displayLabel) || (modelData && modelData.name) || "")
            icon.name: (modelData && modelData.isPrimary) ? "starred-symbolic" : "monitor"
            onClicked: {
                // Capture by value because Qt.callLater fires after
                // the menu's onClicked stack unwinds — the model
                // delegate's row data is no longer guaranteed valid
                // (the Instantiator may rebuild on the same tick).
                var screenName = _screenName;
                var layoutId = layoutContextMenu.layoutId;
                // SIGSEGV-avoidance: setting `visible = false` on a
                // QtQuick.Controls Menu and then synchronously
                // invoking an action that tears down the parent
                // popup chain can deref the in-flight click target.
                // Defer the close + the controller call until after
                // the click event fully propagates.
                Qt.callLater(function () {
                    layoutContextMenu.visible = false;
                    if (screenName.length > 0)
                        layoutContextMenu.library.editLayoutOnScreen(layoutId, screenName);
                });
            }
        }
    }

    MenuSeparator {
        // The per-screen block above is emptied for templates, so the
        // separator would otherwise sit against nothing.
        visible: layoutContextMenu._cachedScreens.length > 0 && !layoutContextMenu.isTemplate
    }

    MenuItem {
        text: PlacementI18n.i18n("Open in Text Editor")
        icon.name: "document-open"
        onTriggered: {
            if (layoutContextMenu.isTemplate)
                layoutContextMenu.library.openTemplateFile(layoutContextMenu.layoutId);
            else if (layoutContextMenu.isAutotile)
                layoutContextMenu.library.openAlgorithm(layoutContextMenu.library.algorithmIdFromLayoutId(layoutContextMenu.layoutId));
            else
                layoutContextMenu.library.openLayoutFile(layoutContextMenu.layoutId);
        }
    }

    MenuSeparator {}

    MenuItem {
        id: defaultItem

        // Whether THIS entry is already its family's default. It selects the
        // item's CLEARING form, for every family alike (see the block below);
        // it no longer gates the item's enabled state, which now depends only
        // on there being a layout to act on.
        readonly property bool isFamilyDefault: {
            if (!layoutContextMenu.layout)
                return false;

            if (layoutContextMenu.isTemplate)
                return layoutContextMenu.layoutId === layoutContextMenu.appSettings.defaultScrollingTemplate;

            if (layoutContextMenu.isAutotile)
                return layoutContextMenu.layoutId === ("autotile:" + layoutContextMenu.appSettings.defaultAutotileAlgorithm);

            return layoutContextMenu.layoutId === layoutContextMenu.appSettings.defaultLayoutId;
        }

        // All three families can CLEAR their default. Templates clear to an
        // empty slot (the engine falls back to its built-in width and height
        // steps); snapping and tiling clear to the reserved no-layout word,
        // because for them an empty slot means "inherit the bundled pick" —
        // the sentinel is what makes an unassigned screen genuinely get no
        // zones / no tiling, the explicit no-layout state the assignments
        // already carry per context.
        text: defaultItem.isFamilyDefault ? PlacementI18n.i18n("Clear Default") : PlacementI18n.i18n("Set as Default")
        icon.name: defaultItem.isFamilyDefault ? "edit-clear" : "favorite"
        enabled: Boolean(layoutContextMenu.layout)
        onTriggered: {
            // The active page here is a library page, which is never dirty
            // (its store writes immediately). Each family's default key is a
            // staged config key owned by a settings page, so wrap the write in
            // an external-edit envelope naming the owner: value-based
            // dirtiness, the badge, and per-page Discard all land on the page
            // that can actually revert it. The guard runs BEFORE the envelope
            // opens: QML has no RAII, so a throw between begin and end would
            // strand the external-edit stack for the rest of the session.
            if (!layoutContextMenu.appSettings)
                return;
            if (layoutContextMenu.isTemplate) {
                layoutContextMenu.edits.beginExternal("scrolling-columns");
                layoutContextMenu.appSettings.defaultScrollingTemplate = defaultItem.isFamilyDefault ? "" : layoutContextMenu.layoutId;
                layoutContextMenu.edits.endExternal();
            } else if (layoutContextMenu.isAutotile) {
                // Clearing writes the reserved word (PhosphorZones::
                // NoTilingAlgorithm), not an empty string: the setting
                // defaults to a concrete algorithm, so only the sentinel
                // expresses "no default algorithm" (unassigned screens stay
                // in tiling mode but nothing tiles).
                layoutContextMenu.edits.beginExternal("tiling-algorithm");
                layoutContextMenu.appSettings.defaultAutotileAlgorithm = defaultItem.isFamilyDefault ? layoutContextMenu.noLayoutToken : layoutContextMenu.layoutId.replace("autotile:", "");
                layoutContextMenu.edits.endExternal();
            } else {
                // Same shape for snapping (PhosphorZones::NoSnappingLayout):
                // an EMPTY defaultLayoutId falls back to the first registered
                // layout, so only the sentinel gives unassigned screens no
                // zones at all.
                layoutContextMenu.edits.beginExternal("snapping-window-behavior");
                layoutContextMenu.appSettings.defaultLayoutId = defaultItem.isFamilyDefault ? layoutContextMenu.noLayoutToken : layoutContextMenu.layoutId;
                layoutContextMenu.edits.endExternal();
            }
        }
    }

    MenuItem {
        text: layoutContextMenu.layout && layoutContextMenu.layout.hiddenFromSelector ? PlacementI18n.i18n("Show in Zone Selector") : PlacementI18n.i18n("Hide from Zone Selector")
        icon.name: layoutContextMenu.layout && layoutContextMenu.layout.hiddenFromSelector ? "view-visible" : "view-hidden"
        visible: !layoutContextMenu.isTemplate
        onTriggered: layoutContextMenu.library.setHidden(layoutContextMenu.layoutId, !(layoutContextMenu.layout && layoutContextMenu.layout.hiddenFromSelector))
    }

    MenuItem {
        readonly property bool perLayoutAuto: Boolean(layoutContextMenu.layout && layoutContextMenu.layout.autoAssign === true)
        readonly property bool globalAuto: Boolean(layoutContextMenu.appSettings && layoutContextMenu.appSettings.autoAssignAllLayouts === true)

        text: globalAuto ? PlacementI18n.i18n("Auto-assign forced on (global setting)") : (perLayoutAuto ? PlacementI18n.i18n("Disable Auto-assign") : PlacementI18n.i18n("Enable Auto-assign"))
        icon.name: (perLayoutAuto || globalAuto) ? "window-duplicate" : "window-new"
        visible: !layoutContextMenu.isAutotile && !layoutContextMenu.isTemplate
        enabled: !globalAuto
        onTriggered: layoutContextMenu.library.setAutoAssign(layoutContextMenu.layoutId, !perLayoutAuto)
    }

    // Sentinel separators that flank the aspect-ratio submenu's
    // insert position. showForLayout() inserts the submenu between
    // them (after `aspectRatioMarker`) in snap mode and removes it
    // in autotile mode. Gate visibility on both `!isAutotile` AND
    // the actual reconciled menu kind tracked in
    // `_aspectRatioMenuKind` — relying solely on `!isAutotile`
    // would show two empty separators during the brief window
    // between layout assignment and showForLayout()'s
    // insertMenu/takeMenu reconciliation when the menu rebuilds
    // (e.g. a layout swap in-place).
    MenuSeparator {
        id: aspectRatioMarker

        visible: !layoutContextMenu.isAutotile && layoutContextMenu._aspectRatioMenuKind === "snap"
    }

    MenuSeparator {
        visible: !layoutContextMenu.isAutotile && layoutContextMenu._aspectRatioMenuKind === "snap"
    }

    MenuItem {
        text: PlacementI18n.i18n("Duplicate")
        icon.name: "edit-copy"
        visible: !layoutContextMenu.isAutotile
        onTriggered: {
            if (layoutContextMenu.isTemplate)
                layoutContextMenu.library.duplicateTemplate(layoutContextMenu.layoutId);
            else
                layoutContextMenu.library.duplicateLayout(layoutContextMenu.layoutId);
        }
    }

    MenuItem {
        text: PlacementI18n.i18n("Export")
        icon.name: "document-export"
        visible: !layoutContextMenu.isAutotile
        onTriggered: layoutContextMenu.exportRequested(layoutContextMenu.layoutId, layoutContextMenu.isTemplate)
    }

    MenuSeparator {
        visible: Boolean(layoutContextMenu.layout && !layoutContextMenu.layout.isSystem && !layoutContextMenu.isAutotile)
    }

    MenuItem {
        text: PlacementI18n.i18n("Delete")
        icon.name: "edit-delete"
        visible: Boolean(layoutContextMenu.layout && !layoutContextMenu.layout.isSystem && !layoutContextMenu.isAutotile)
        onTriggered: layoutContextMenu.deleteRequested(layoutContextMenu.layout)
    }

    MenuSeparator {
        visible: layoutContextMenu.isAutotile
    }

    MenuItem {
        text: PlacementI18n.i18n("Duplicate")
        icon.name: "edit-copy"
        visible: layoutContextMenu.isAutotile
        onTriggered: layoutContextMenu.library.duplicateAlgorithm(layoutContextMenu.library.algorithmIdFromLayoutId(layoutContextMenu.layoutId))
    }

    MenuItem {
        text: PlacementI18n.i18n("Export")
        icon.name: "document-export"
        visible: layoutContextMenu.isAutotile
        onTriggered: layoutContextMenu.exportRequested(layoutContextMenu.layoutId, false)
    }

    MenuSeparator {
        visible: Boolean(layoutContextMenu.isAutotile && layoutContextMenu.layout && !layoutContextMenu.layout.isSystem)
    }

    MenuItem {
        text: PlacementI18n.i18n("Delete")
        icon.name: "edit-delete"
        visible: Boolean(layoutContextMenu.isAutotile && layoutContextMenu.layout && !layoutContextMenu.layout.isSystem)
        onTriggered: layoutContextMenu.deleteRequested(layoutContextMenu.layout)
    }
}
