// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami
import org.phosphor.animation
import "../../js/SearchAnchorHelpers.js" as SearchAnchors
import org.phosphor.placementsettings

/**
 * @brief Grid delegate for displaying a single layout card
 *
 * Single Responsibility: Render a layout card with thumbnail, info, and interaction.
 *
 * The root is a Control from QtQuick.Templates. It supplies visualFocus, and
 * the style makes no item for each card. The root is a focus scope. A child
 * with focus would keep the focus of the card, so the corner buttons set
 * Qt.NoFocus. Only focus from the keyboard (Tab, Backtab, a shortcut) draws
 * the focus frame. Focus from a click draws none. Focus that comes back when
 * a menu or a dialog closes, or when the window is activated again, draws none
 * either, even when the keyboard opened the menu or the dialog. Every Qt Quick
 * Controls control does the same.
 */
T.Control {
    id: root

    required property var modelData
    required property int index
    required property var appSettings
    // The LayoutLibrary part of the page: the per-layout flags
    // (setAutoAssign, setHidden). Required, matching this file's
    // explicit-dependency policy for everything the delegate touches.
    required property QtObject library
    required property real cellWidth
    required property real cellHeight
    property int viewMode: 0 // 0 = Snapping Layouts, 1 = Auto Tile, 2 = Scrolling Templates
    // The full autotile default ID including prefix, for comparison. Only
    // evaluated for autotile cards so snapping and template cards do not
    // re-evaluate on an unrelated autotile-default change.
    readonly property string autotileDefaultId: root.viewMode === 1 ? "autotile:" + root.appSettings.defaultAutotileAlgorithm : ""
    // A template card's zoneCount carries the number of bands its preview
    // draws, and that comes from one of three sources: the template's starting
    // columns, the width presets when it has no starting columns, or the single
    // fallback band a template with neither draws (at its own default width
    // when that width is a fraction, at half width otherwise).
    // Bands off the right edge are dropped either way. Only the first source is
    // literally a column count, so the footer and the accessible description say
    // "widths", which is true of all three.
    readonly property bool isTemplateCard: root.viewMode === 2 || root.modelData.isScrollingTemplate === true
    // Global "Auto-assign for all layouts" master toggle (#370). Read once at
    // the root so child controls (auto-assign button, CategoryBadge) share a
    // single binding and stay consistent.
    readonly property bool globalAutoAssign: root.appSettings.autoAssignAllLayouts === true
    // The selection cursor (the card Return edits), bound by the hosting page
    // against its selectedLayoutId. Drawn as the card's outer border, never as
    // the shared card's highlight, which marks the card in use.
    property bool isSelected: false
    property bool isHovered: false
    // The labels of the screens that run this card, as one list of the
    // current locale. Not empty marks the card in use.
    property string inUseScreens: ""
    readonly property bool isInUse: inUseScreens.length > 0
    // The sentence that names those screens, built only for a card in use.
    readonly property string inUseText: root.isInUse ? PlacementI18n.i18nc("@info:tooltip %1 is a list of screen names", "In use on %1.", root.inUseScreens) : ""
    // Inner padding of the card body (border → content). Single-sourced so the
    // corner status/toggle icons cannot drift off-corner if the body inset
    // changes. They offset back out past this inset with a negative anchor
    // margin to sit near the card corner.
    readonly property real _bodyInset: Kirigami.Units.largeSpacing
    // Inset of the keyboard focus frame from the card border. The corner
    // rows sit inside the frame, so the frame never runs under their icons.
    readonly property real _frameInset: Kirigami.Units.smallSpacing
    // When false, the delegate's right-click context-menu affordance is
    // suppressed entirely (the underlying MouseArea drops RightButton
    // from `acceptedButtons`). A page with no layout context menu (the page
    // is not in a window yet) sets this false to avoid a silent right-click
    // no-op.
    property bool contextMenuEnabled: true

    // Signals
    // Parameterless on purpose: every consumer routes by the card's id
    // (modelData.id), and an index parameter invites being mistaken for a
    // routing key in an id-routed page.
    signal selected
    signal activated(string layoutId)
    signal deleteRequested(var layout)
    signal contextMenuRequested(var layout)

    width: cellWidth
    height: cellHeight

    // Register a per-layout deep-link anchor ("layout:<id>") with the host
    // page's reveal registry so a layouts search result scrolls to and pulses
    // this exact card (expanding its group card if collapsed). Deferred via
    // callLater so the subtree is attached before the parent-chain walk; mirrors
    // RuleSectionList's per-row registration. No-op when hosted outside a
    // SettingsFlickable (pageFor returns null).
    // The key this delegate registered under, captured at registration time.
    // Deregistration must NOT re-read modelData: during a model reset the
    // delegate's modelData detaches before Component.onDestruction runs, so a
    // guard on it skips the unregister entirely and leaves the page's anchor
    // map pointing at a destroyed Item. That is the same leak the guard was meant
    // to prevent. Caching the id makes the two halves symmetric by construction.
    property string _anchorId: ""

    Component.onCompleted: Qt.callLater(function () {
        // The coalesced callback can fire after this delegate has been
        // destroyed (model churn during fast filtering/reloads); the dying
        // context resolves ids to undefined/null. Bail before dereferencing
        // rather than throwing (same guard as LayoutComboBox._doRebuild).
        if (typeof root === "undefined" || !root || !root.modelData)
            return;
        var pg = SearchAnchors.pageFor(root);
        if (pg) {
            root._anchorId = "layout:" + root.modelData.id;
            pg.registerSearchAnchor(root._anchorId, root);
        }
    })
    Component.onDestruction: {
        // Empty means registration never happened (no hosting page, or the
        // delegate died before the callLater ran), so there is nothing to shed.
        if (root._anchorId.length === 0)
            return;
        var pg = SearchAnchors.pageFor(root);
        if (pg)
            pg.unregisterSearchAnchor(root._anchorId, root);
    }

    Accessible.name: modelData.displayName || (root.isTemplateCard ? PlacementI18n.i18n("Unnamed Template") : (root.viewMode === 1 ? PlacementI18n.i18n("Unnamed Algorithm") : PlacementI18n.i18n("Unnamed Layout")))
    Accessible.description: {
        const shape = root.isTemplateCard ? PlacementI18n.i18np("Template with %n width", "Template with %n widths", modelData.zoneCount || 0) : PlacementI18n.i18np("Layout with %n zone", "Layout with %n zones", modelData.zoneCount || 0);
        return root.isInUse ? PlacementI18n.i18nc("@info:accessible %1 describes the card, %2 is the sentence that names the screens it is in use on", "%1. %2", shape, root.inUseText) : shape;
    }
    Accessible.role: Accessible.ListItem
    Accessible.focusable: true
    // Keyboard reachability for the Keys handlers below (matches
    // WizardTemplateCard): without a tab stop the card can never gain
    // active focus inside the hosting Flow, making them dead code. The click
    // gives focus itself (the MouseArea below), with the mouse as the reason.
    focusPolicy: Qt.TabFocus
    // Select before activating, matching the mouse path (single-click selects,
    // double-click delivers selection then activation) so keyboard activation
    // never leaves a stale selection highlight on another card.
    Keys.onReturnPressed: {
        root.selected();
        root.activated(root.modelData.id);
    }
    // Numpad Enter alias, matching the sibling card components.
    Keys.onEnterPressed: {
        root.selected();
        root.activated(root.modelData.id);
    }
    // Space selects without activating (WizardTemplateCard/PositionPicker
    // semantics).
    Keys.onSpacePressed: root.selected()
    Keys.onDeletePressed: {
        // Only system items are undeletable; user (non-system) algorithms are
        // deletable via the context menu, so keyboard Delete matches that path.
        if (!root.modelData.isSystem)
            root.deleteRequested(root.modelData);
    }
    // Keyboard route to the context menu (Menu key / Shift+F10): the menu is
    // the sole home of several card actions (Duplicate, Export, the current
    // default's Clear Default), so it cannot stay mouse-only.
    Keys.onMenuPressed: {
        if (root.contextMenuEnabled) {
            root.selected();
            root.contextMenuRequested(root.modelData);
        }
    }

    // HoverHandler for hover state. It is immune to scale transform geometry changes
    // that cause MouseArea.containsMouse to flicker at card boundaries.
    HoverHandler {
        id: cardHoverHandler

        onHoveredChanged: root.isHovered = hovered
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: root.contextMenuEnabled ? (Qt.LeftButton | Qt.RightButton) : Qt.LeftButton
        hoverEnabled: false
        onClicked: mouse => {
            // Move active focus to the clicked card so a previously
            // keyboard-focused card doesn't keep the focus frame and receive
            // subsequent Return/Delete presses.
            root.forceActiveFocus(Qt.MouseFocusReason);
            if (mouse.button === Qt.RightButton) {
                root.selected();
                root.contextMenuRequested(root.modelData);
            } else {
                root.selected();
            }
        }
        onDoubleClicked: mouse => {
            if (mouse.button === Qt.LeftButton)
                root.activated(root.modelData.id);
        }
    }

    Rectangle {
        id: cardBackground

        anchors.fill: parent
        anchors.margins: Kirigami.Units.smallSpacing
        radius: Kirigami.Units.smallSpacing * 1.5
        Kirigami.Theme.colorSet: Kirigami.Theme.View
        Kirigami.Theme.inherit: false
        // Neutral surface only. The border below is the selection, and the
        // shared LayoutCard inside the thumbnail paints the hover fill and
        // the in-use highlight.
        color: Kirigami.Theme.backgroundColor
        border.width: root.isSelected ? 2 : 1
        border.color: {
            // The selection, kept at the delegate level with
            // Kirigami.Theme.focusColor per the color map. LayoutCard's
            // highlight marks the card in use, and keyboard focus is the
            // inset frame below.
            if (root.isSelected)
                return Kirigami.Theme.focusColor;

            // Framework-canonical separator mix (Kirigami.Theme has no
            // separatorColor role; this matches Kirigami.Separator).
            return Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, Kirigami.Theme.frameContrast);
        }

        // The keyboard focus: a frame inset from the border, with a gap, so it
        // reads apart from the solid border of the selection. A card can be
        // selected and focused at once, and then shows both.
        Rectangle {
            objectName: "focusFrame"
            anchors.fill: parent
            anchors.margins: root._frameInset
            radius: Math.max(0, cardBackground.radius - root._frameInset)
            visible: root.visualFocus
            color: "transparent"
            border.width: 1
            border.color: Kirigami.Theme.focusColor
        }

        ColumnLayout {
            anchors.fill: parent
            // Standard inner padding so the content (status icons, thumbnail,
            // footer) doesn't hug the card border. smallSpacing was too tight.
            anchors.margins: root._bodyInset
            spacing: Kirigami.Units.smallSpacing

            // Thumbnail area
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                // Dim thumbnail when hidden
                opacity: root.modelData.hiddenFromSelector ? 0.5 : 1

                LayoutThumbnail {
                    id: layoutThumbnail

                    objectName: "thumbnail"
                    anchors.centerIn: parent
                    // Fit-size the preview box to the available card area
                    // instead of scale-transforming the whole thumbnail down:
                    // a scale transform shrinks the name/badge text with the
                    // zone graphic, making it unreadable in small cards. Fit
                    // mode resizes only the geometry; text stays natural size.
                    fitWidth: Math.max(1, parent.width)
                    fitHeight: Math.max(1, parent.height)
                    layout: root.modelData
                    isActive: root.isInUse
                    isHovered: root.isHovered
                    globalAutoAssign: root.globalAutoAssign
                    fontFamily: root.appSettings ? root.appSettings.labelFontFamily : ""
                    fontSizeScale: root.appSettings ? root.appSettings.labelFontSizeScale : 1
                    fontWeight: root.appSettings ? root.appSettings.labelFontWeight : Font.DemiBold
                    fontItalic: root.appSettings ? root.appSettings.labelFontItalic : false
                    fontUnderline: root.appSettings ? root.appSettings.labelFontUnderline : false
                    fontStrikeout: root.appSettings ? root.appSettings.labelFontStrikeout : false
                    // No strip axis ticks here, deliberately. The library browses
                    // templates with no target screen in hand, and the bands it
                    // draws are laid out screen-agnostically (always left to
                    // right, see appendScrollingTemplatePreviews). So a tick
                    // resolved from the global ladder can point across its own
                    // bands on a vertical strip, and says "horizontal" for the
                    // default Auto axis whatever the monitor is shaped like.
                    // The Monitors page carries the ticks, where a real screen
                    // resolves both the bands and the axis together.

                    // Hover the preview to read the layout/algorithm description.
                    // Scoped to the thumbnail graphic (not the whole card) so it
                    // never duels with the corner status-icon / toggle tooltips,
                    // which sit clear of the centered preview. Hidden when the
                    // model carries no description (user layouts often have none).
                    readonly property string descriptionText: root.modelData.description !== undefined ? root.modelData.description : ""

                    HoverHandler {
                        id: thumbnailHover
                    }

                    ToolTip.delay: Kirigami.Units.toolTipDelay
                    ToolTip.visible: thumbnailHover.hovered && layoutThumbnail.descriptionText.length > 0
                    ToolTip.text: layoutThumbnail.descriptionText
                }

                // Top-left indicator row (default star + restriction badge)
                Row {
                    // Status icons use ToolTip.delay instead of HoverHandler to
                    // avoid "mouse grabber ambiguous" warnings.  HoverHandler on
                    // small items inside a parent MouseArea creates competing
                    // hover targets that Qt cannot resolve unambiguously.

                    anchors.top: parent.top
                    anchors.left: parent.left
                    // The content column is inset by _bodyInset, but these corner
                    // status icons read better tucked near the card edge. Offset
                    // back out past the column inset so they sit a small padding
                    // inside the focus frame, not at the thumbnail's corner.
                    anchors.topMargin: root._frameInset + Kirigami.Units.smallSpacing - root._bodyInset
                    anchors.leftMargin: root._frameInset + Kirigami.Units.smallSpacing - root._bodyInset
                    spacing: Kirigami.Units.smallSpacing / 2

                    Kirigami.Icon {
                        id: defaultIcon

                        source: "favorite"
                        visible: {
                            if (root.viewMode === 2)
                                return root.modelData.id === root.appSettings.defaultScrollingTemplate;

                            if (root.viewMode === 1)
                                return root.modelData.id === root.autotileDefaultId;

                            return root.modelData.id === root.appSettings.defaultLayoutId;
                        }
                        width: Kirigami.Units.iconSizes.small
                        height: Kirigami.Units.iconSizes.small
                        color: Kirigami.Theme.textColor
                        ToolTip.delay: Kirigami.Units.toolTipDelay
                        ToolTip.visible: defaultIconMA.containsMouse && visible
                        ToolTip.text: {
                            if (root.viewMode === 2)
                                return PlacementI18n.i18n("Default scrolling template");

                            if (root.viewMode === 1)
                                return PlacementI18n.i18n("Default autotile algorithm");

                            return PlacementI18n.i18n("Default layout");
                        }

                        MouseArea {
                            id: defaultIconMA

                            anchors.fill: parent
                            hoverEnabled: true
                            acceptedButtons: Qt.NoButton
                        }
                    }

                    Kirigami.Icon {
                        source: root.modelData.isSystem ? "lock" : "document-edit"
                        visible: root.modelData.isSystem === true || root.modelData.hasSystemOrigin === true
                        width: Kirigami.Units.iconSizes.small
                        height: Kirigami.Units.iconSizes.small
                        color: Kirigami.Theme.disabledTextColor
                        ToolTip.delay: Kirigami.Units.toolTipDelay
                        ToolTip.visible: systemIconMA.containsMouse && visible
                        ToolTip.text: {
                            if (root.modelData.isScrollingTemplate && root.modelData.isSystem)
                                return PlacementI18n.i18n("Built-in template. Editing stores your own copy.");

                            if (root.modelData.isAutotile && root.modelData.isSystem)
                                return PlacementI18n.i18n("Bundled algorithm");

                            if (root.modelData.isSystem)
                                return PlacementI18n.i18n("System layout (read-only)");

                            if (root.modelData.isScrollingTemplate)
                                return PlacementI18n.i18n("Edited copy of a built-in template. Deleting it brings the built-in one back.");

                            return PlacementI18n.i18n("Modified system layout");
                        }

                        MouseArea {
                            id: systemIconMA

                            anchors.fill: parent
                            hoverEnabled: true
                            acceptedButtons: Qt.NoButton
                        }
                    }

                    Kirigami.Icon {
                        source: "view-filter"
                        visible: {
                            var d = root.modelData;
                            var s = d.allowedScreens;
                            var k = d.allowedDesktops;
                            var a = d.allowedActivities;
                            return (s !== undefined && s !== null && s.length > 0) || (k !== undefined && k !== null && k.length > 0) || (a !== undefined && a !== null && a.length > 0);
                        }
                        width: Kirigami.Units.iconSizes.small
                        height: Kirigami.Units.iconSizes.small
                        color: Kirigami.Theme.disabledTextColor
                        ToolTip.delay: Kirigami.Units.toolTipDelay
                        ToolTip.visible: filterIconMA.containsMouse && visible
                        ToolTip.text: PlacementI18n.i18n("This layout is restricted to specific screens, desktops, or activities")

                        MouseArea {
                            id: filterIconMA

                            anchors.fill: parent
                            hoverEnabled: true
                            acceptedButtons: Qt.NoButton
                        }
                    }
                }

                // Top-right toggle buttons (autoAssign and hidden are independent:
                // a layout can be hidden from the zone selector while still auto-assigning
                // new windows when active via screen/desktop/activity assignment)
                Row {
                    anchors.top: parent.top
                    anchors.right: parent.right
                    // See the top-left row: offset back out past the column's
                    // _bodyInset so the toggle buttons sit near the card corner,
                    // inside the focus frame.
                    anchors.topMargin: root._frameInset + Kirigami.Units.smallSpacing / 2 - root._bodyInset
                    anchors.rightMargin: root._frameInset + Kirigami.Units.smallSpacing / 2 - root._bodyInset
                    spacing: 0

                    // Auto-assign toggle (hidden for autotile, because the tiling engine manages those).
                    // When the global "Auto-assign for all layouts" master toggle is on (#370),
                    // every layout effectively auto-assigns regardless of its per-layout flag,
                    // so this button is forced into the on appearance and disabled to make the
                    // override visible (the per-layout flag is preserved underneath).
                    ToolButton {
                        readonly property bool perLayoutAuto: root.modelData.autoAssign === true
                        readonly property bool globalAuto: root.globalAutoAssign
                        readonly property bool effectiveAuto: perLayoutAuto || globalAuto

                        function tooltipText() {
                            if (globalAuto)
                                return PlacementI18n.i18n("Auto-assign is forced on for all layouts by the global setting (Snapping → Behavior → Window Handling). Turn that off to control this layout individually.");

                            if (perLayoutAuto)
                                return PlacementI18n.i18n("Auto-assign is on, so new windows fill empty zones. Click to disable.");

                            return PlacementI18n.i18n("Click to auto-assign new windows to empty zones");
                        }

                        // The card is a focus scope. A focusable child would keep the card's
                        // focus, so Tab or a click on the card would land here. The context
                        // menu (Menu key) holds both toggles for the keyboard.
                        focusPolicy: Qt.NoFocus
                        width: Kirigami.Units.iconSizes.small + Kirigami.Units.smallSpacing
                        height: width
                        padding: 0
                        visible: root.modelData.isAutotile !== true && root.modelData.isScrollingTemplate !== true && (root.isHovered || effectiveAuto)
                        enabled: !globalAuto
                        icon.name: effectiveAuto ? "window-duplicate" : "window-new"
                        icon.width: Kirigami.Units.iconSizes.small
                        icon.height: Kirigami.Units.iconSizes.small
                        icon.color: effectiveAuto ? Kirigami.Theme.textColor : Kirigami.Theme.disabledTextColor
                        onClicked: root.library.setAutoAssign(root.modelData.id, !perLayoutAuto)
                        Accessible.name: PlacementI18n.i18n("Auto-assign layout")
                        ToolTip.visible: hovered
                        ToolTip.text: tooltipText()
                    }

                    // Visibility toggle
                    ToolButton {
                        // The card is a focus scope. A focusable child would keep the card's
                        // focus, so Tab or a click on the card would land here. The context
                        // menu (Menu key) holds both toggles for the keyboard.
                        focusPolicy: Qt.NoFocus
                        width: Kirigami.Units.iconSizes.small + Kirigami.Units.smallSpacing
                        height: width
                        padding: 0
                        visible: root.modelData.isScrollingTemplate !== true && (root.isHovered || root.modelData.hiddenFromSelector === true)
                        icon.name: root.modelData.hiddenFromSelector ? "view-hidden" : "view-visible"
                        icon.width: Kirigami.Units.iconSizes.small
                        icon.height: Kirigami.Units.iconSizes.small
                        icon.color: root.modelData.hiddenFromSelector ? Kirigami.Theme.disabledTextColor : Kirigami.Theme.textColor
                        onClicked: root.library.setHidden(root.modelData.id, !root.modelData.hiddenFromSelector)
                        Accessible.name: PlacementI18n.i18n("Toggle layout visibility")
                        ToolTip.visible: hovered
                        ToolTip.text: root.modelData.hiddenFromSelector ? PlacementI18n.i18n("Hidden from zone selector. Click to show.") : PlacementI18n.i18n("Visible in zone selector. Click to hide.")
                    }
                }
            }

            // Info row. The category/capability/aspect-ratio badges are now
            // rendered by the shared LayoutCard inside the thumbnail (same
            // badge row the popups show), so only the zone count remains here.
            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                Layout.maximumWidth: parent.width
                spacing: Kirigami.Units.smallSpacing

                Label {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    font.pointSize: SmallText.pointSize
                    color: Kirigami.Theme.disabledTextColor
                    text: root.isTemplateCard ? PlacementI18n.i18np("%n width", "%n widths", root.modelData.zoneCount || 0) : PlacementI18n.i18np("%n zone", "%n zones", root.modelData.zoneCount || 0)
                }

                Label {
                    objectName: "inUseLabel"
                    visible: root.isInUse
                    font.pointSize: SmallText.pointSize
                    font.weight: Font.DemiBold
                    color: Kirigami.Theme.textColor
                    text: PlacementI18n.i18nc("@info:status the layout card runs on a screen", "In use")
                    // The card's accessible description already says where it
                    // is in use, so the label is not read a second time.
                    Accessible.ignored: true

                    MouseArea {
                        id: inUseMA

                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.NoButton
                    }

                    // The screen labels come from the monitors (EDID) or the
                    // daemon. The tooltip shows them as plain text, so a label
                    // never reads as markup.
                    ToolTip {
                        delay: Kirigami.Units.toolTipDelay
                        visible: inUseMA.containsMouse && parent.visible

                        // The width is capped, so a long list of screens
                        // wraps. A Label alone gives the popup its unwrapped
                        // width.
                        contentItem: Item {
                            implicitWidth: Math.min(Kirigami.Units.gridUnit * 14, inUseTip.implicitWidth)
                            implicitHeight: inUseTip.implicitHeight

                            Label {
                                id: inUseTip

                                width: parent.width
                                text: root.inUseText
                                textFormat: Text.PlainText
                                wrapMode: Text.Wrap
                            }
                        }
                    }
                }
            }
        }

        Behavior on border.color {
            PhosphorMotionAnimation {
                profile: "widget.hover"
                durationOverride: Kirigami.Units.shortDuration
            }
        }

        transform: Scale {
            origin.x: cardBackground.width / 2
            origin.y: cardBackground.height / 2
            xScale: root.isHovered ? 1.02 : 1
            yScale: root.isHovered ? 1.02 : 1

            Behavior on xScale {
                PhosphorMotionAnimation {
                    profile: "widget.hover"
                    durationOverride: Kirigami.Units.shortDuration
                }
            }

            Behavior on yScale {
                PhosphorMotionAnimation {
                    profile: "widget.hover"
                    durationOverride: Kirigami.Units.shortDuration
                }
            }
        }
    }
}
