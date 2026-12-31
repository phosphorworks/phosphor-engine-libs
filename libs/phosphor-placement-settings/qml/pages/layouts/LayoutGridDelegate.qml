// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import "../../js/SearchAnchorHelpers.js" as SearchAnchors
import org.phosphor.placementsettings

// Grid delegate for displaying a single layout, algorithm, or scrolling
// template card with thumbnail, status indicators, quick toggles, and
// keyboard/pointer interaction.
T.Control {
    id: root

    Keys.forwardTo: HeldKeys

    required property var modelData
    required property int index
    required property var appSettings
    required property QtObject library
    required property real cellWidth
    required property real cellHeight
    property int viewMode: 0
    readonly property string autotileDefaultId: root.viewMode === 1 ? "autotile:" + (root.appSettings ? root.appSettings.defaultAutotileAlgorithm : "") : ""
    readonly property bool isTemplateCard: root.viewMode === 2 || (root.modelData && root.modelData.isScrollingTemplate === true)
    readonly property bool globalAutoAssign: Boolean(root.appSettings && root.appSettings.autoAssignAllLayouts === true)
    property bool isSelected: false
    property bool isHovered: false
    property string inUseScreens: ""
    readonly property bool isInUse: inUseScreens.length > 0
    readonly property string inUseText: root.isInUse ? PlacementI18n.i18nc("@info:tooltip %1 is a list of screen names", "In use on %1.", root.inUseScreens) : ""
    readonly property real _bodyInset: Metrics.space12
    readonly property real _frameInset: Metrics.space4
    property bool contextMenuEnabled: true
    property string _anchorId: ""
    readonly property int _zoneCount: Number(root.modelData ? (root.modelData.zoneCount || 0) : 0)
    readonly property string _countText: {
        if (root.isTemplateCard)
            return root._zoneCount === 1 ? PlacementI18n.i18n("1 width") : PlacementI18n.i18n("%1 widths", root._zoneCount);
        return root._zoneCount === 1 ? PlacementI18n.i18n("1 zone") : PlacementI18n.i18n("%1 zones", root._zoneCount);
    }

    signal selected
    signal activated(string layoutId)
    signal deleteRequested(var layout)
    signal contextMenuRequested(var layout)

    objectName: root.modelData && root.modelData.id ? ("layoutGridCard_" + root.modelData.id) : "layoutGridCard"
    width: cellWidth
    height: cellHeight
    padding: 0
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    activeFocusOnTab: true

    Component.onCompleted: Qt.callLater(function () {
        if (typeof root === "undefined" || !root || !root.modelData)
            return;
        const pg = SearchAnchors.pageFor(root);
        if (pg) {
            root._anchorId = "layout:" + root.modelData.id;
            pg.registerSearchAnchor(root._anchorId, root);
        }
    })
    Component.onDestruction: {
        if (root._anchorId.length === 0)
            return;
        const pg = SearchAnchors.pageFor(root);
        if (pg)
            pg.unregisterSearchAnchor(root._anchorId, root);
    }

    Accessible.name: (root.modelData && root.modelData.displayName) || (root.isTemplateCard ? PlacementI18n.i18n("Unnamed Template") : (root.viewMode === 1 ? PlacementI18n.i18n("Unnamed Algorithm") : PlacementI18n.i18n("Unnamed Layout")))
    Accessible.description: {
        const shape = root.isTemplateCard ? (root._zoneCount === 1 ? PlacementI18n.i18n("Template with 1 width") : PlacementI18n.i18n("Template with %1 widths", root._zoneCount)) : (root._zoneCount === 1 ? PlacementI18n.i18n("Layout with 1 zone") : PlacementI18n.i18n("Layout with %1 zones", root._zoneCount));
        return root.isInUse ? PlacementI18n.i18nc("@info:accessible %1 describes the card, %2 is the sentence that names the screens it is in use on", "%1. %2", shape, root.inUseText) : shape;
    }
    Accessible.role: Accessible.ListItem
    Accessible.focusable: true

    Keys.onReturnPressed: event => {
        if (event.isAutoRepeat) {
            event.accepted = true;
            return;
        }
        event.accepted = true;
        root.selected();
        if (root.modelData)
            root.activated(String(root.modelData.id || ""));
    }
    Keys.onEnterPressed: event => {
        if (event.isAutoRepeat) {
            event.accepted = true;
            return;
        }
        event.accepted = true;
        root.selected();
        if (root.modelData)
            root.activated(String(root.modelData.id || ""));
    }
    Keys.onSpacePressed: event => {
        if (event.isAutoRepeat) {
            event.accepted = true;
            return;
        }
        event.accepted = true;
        root.selected();
    }
    Keys.onDeletePressed: event => {
        if (event.isAutoRepeat) {
            event.accepted = true;
            return;
        }
        if (root.modelData && !root.modelData.isSystem) {
            event.accepted = true;
            root.deleteRequested(root.modelData);
        }
    }
    Keys.onMenuPressed: event => {
        if (root.contextMenuEnabled && root.modelData) {
            event.accepted = true;
            root.selected();
            root.contextMenuRequested(root.modelData);
        }
    }

    HoverHandler {
        id: cardHoverHandler

        onHoveredChanged: root.isHovered = hovered
    }

    background: Rectangle {
        id: cardBackground

        anchors.fill: parent
        anchors.margins: Metrics.space4
        radius: Metrics.radiusCard
        color: Theme.card
        border.width: root.isSelected ? Metrics.focusWidth : Metrics.lineWidth
        border.color: root.isSelected ? Theme.accent : (root.isHovered ? Theme.tint(Theme.accent, 0.5) : Theme.line)

        Behavior on border.color {
            Tint {}
        }

        // Inset keyboard focus frame so selection border and keyboard focus
        // remain distinct when both are active.
        Rectangle {
            objectName: "focusFrame"
            anchors.fill: parent
            anchors.margins: root._frameInset
            radius: Math.max(0, cardBackground.radius - root._frameInset)
            visible: root.visualFocus
            color: "transparent"
            border.width: Metrics.lineWidth
            border.color: Theme.focus
        }
    }

    contentItem: Item {
        anchors.fill: parent
        anchors.margins: Metrics.space4 + root._bodyInset

        // Card-wide click target sits below thumbnailArea and the corner
        // IconButtons so clicks on the corner buttons reach them directly.
        MouseArea {
            anchors.fill: parent
            anchors.margins: -(Metrics.space4 + root._bodyInset)
            acceptedButtons: root.contextMenuEnabled ? (Qt.LeftButton | Qt.RightButton) : Qt.LeftButton
            hoverEnabled: false
            onClicked: mouse => {
                root.forceActiveFocus(Qt.MouseFocusReason);
                root.selected();
                if (mouse.button === Qt.RightButton && root.modelData)
                    root.contextMenuRequested(root.modelData);
            }
            onDoubleClicked: mouse => {
                if (mouse.button === Qt.LeftButton && root.modelData)
                    root.activated(String(root.modelData.id || ""));
            }
        }

        // Thumbnail region (fills height above the info footer).
        Item {
            id: thumbnailArea

            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: infoRow.top
            anchors.bottomMargin: Metrics.space6
            opacity: root.modelData && root.modelData.hiddenFromSelector ? Theme.disabled : 1

            LayoutThumbnail {
                id: layoutThumbnail

                readonly property string descriptionText: (root.modelData && root.modelData.description !== undefined) ? String(root.modelData.description) : ""

                objectName: "thumbnail"
                anchors.centerIn: parent
                fitWidth: Math.max(1, thumbnailArea.width > 0 ? thumbnailArea.width : (root.cellWidth - 2 * (Metrics.space4 + root._bodyInset)))
                fitHeight: Math.max(1, thumbnailArea.height > 0 ? thumbnailArea.height : (root.cellHeight - 2 * (Metrics.space4 + root._bodyInset) - Metrics.lineCaption - Metrics.space6))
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

                HoverHandler {
                    id: thumbnailHover
                }

                Style.ToolTip {
                    visible: thumbnailHover.hovered && layoutThumbnail.descriptionText.length > 0
                    text: layoutThumbnail.descriptionText
                    delay: 500
                }
            }

            // Top-left indicator icons (default star, system/modified, restricted).
            Row {
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.topMargin: root._frameInset + Metrics.space4 - root._bodyInset
                anchors.leftMargin: root._frameInset + Metrics.space4 - root._bodyInset
                spacing: Metrics.space2

                Item {
                    id: defaultBadge

                    readonly property bool isDefault: {
                        if (!root.modelData || !root.appSettings)
                            return false;
                        if (root.viewMode === 2)
                            return root.modelData.id === root.appSettings.defaultScrollingTemplate;
                        if (root.viewMode === 1)
                            return root.modelData.id === root.autotileDefaultId;
                        return root.modelData.id === root.appSettings.defaultLayoutId;
                    }

                    width: Metrics.iconSmall
                    height: Metrics.iconSmall
                    visible: isDefault

                    Icon {
                        anchors.centerIn: parent
                        name: "star"
                        size: Metrics.iconSmall
                        color: Theme.accent
                    }

                    MouseArea {
                        id: defaultIconMA

                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.NoButton
                    }

                    Style.ToolTip {
                        delay: 500
                        visible: defaultIconMA.containsMouse && defaultBadge.visible
                        text: root.viewMode === 2 ? PlacementI18n.i18n("Default scrolling template") : (root.viewMode === 1 ? PlacementI18n.i18n("Default autotile algorithm") : PlacementI18n.i18n("Default layout"))
                    }
                }

                Item {
                    id: originBadge

                    width: Metrics.iconSmall
                    height: Metrics.iconSmall
                    visible: Boolean(root.modelData && (root.modelData.isSystem === true || root.modelData.hasSystemOrigin === true))

                    Icon {
                        anchors.centerIn: parent
                        name: root.modelData && root.modelData.isSystem ? "lock" : "edit"
                        size: Metrics.iconSmall
                        color: Theme.muted
                    }

                    MouseArea {
                        id: systemIconMA

                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.NoButton
                    }

                    Style.ToolTip {
                        delay: 500
                        visible: systemIconMA.containsMouse && originBadge.visible
                        text: {
                            if (!root.modelData)
                                return "";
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
                    }
                }

                Item {
                    id: restrictedBadge

                    width: Metrics.iconSmall
                    height: Metrics.iconSmall
                    visible: {
                        const d = root.modelData;
                        if (!d)
                            return false;
                        const s = d.allowedScreens;
                        const k = d.allowedDesktops;
                        const a = d.allowedActivities;
                        return (s !== undefined && s !== null && s.length > 0) || (k !== undefined && k !== null && k.length > 0) || (a !== undefined && a !== null && a.length > 0);
                    }

                    Icon {
                        anchors.centerIn: parent
                        name: "filter"
                        size: Metrics.iconSmall
                        color: Theme.muted
                    }

                    MouseArea {
                        id: filterIconMA

                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.NoButton
                    }

                    Style.ToolTip {
                        delay: 500
                        visible: filterIconMA.containsMouse && restrictedBadge.visible
                        text: PlacementI18n.i18n("This layout is restricted to specific screens, desktops, or activities")
                    }
                }
            }

            // Top-right quick toggle buttons (non-focusable so card keeps keyboard focus).
            Row {
                anchors.top: parent.top
                anchors.right: parent.right
                anchors.topMargin: root._frameInset + Metrics.space2 - root._bodyInset
                anchors.rightMargin: root._frameInset + Metrics.space2 - root._bodyInset
                spacing: Metrics.space2

                IconButton {
                    id: autoAssignButton

                    readonly property bool perLayoutAuto: Boolean(root.modelData && root.modelData.autoAssign === true)
                    readonly property bool globalAuto: root.globalAutoAssign
                    readonly property bool effectiveAuto: perLayoutAuto || globalAuto

                    function tooltipText(): string {
                        if (globalAuto)
                            return PlacementI18n.i18n("Auto-assign is forced on for all layouts by the global setting (Snapping → Behavior → Window Handling). Turn that off to control this layout individually.");
                        if (perLayoutAuto)
                            return PlacementI18n.i18n("Auto-assign is on, so new windows fill empty zones. Click to disable.");
                        return PlacementI18n.i18n("Click to auto-assign new windows to empty zones");
                    }

                    objectName: "autoAssignButton"
                    focusPolicy: Qt.NoFocus
                    activeFocusOnTab: false
                    width: Metrics.iconSmall + Metrics.space8
                    height: width
                    visible: Boolean(root.modelData && root.modelData.isAutotile !== true && root.modelData.isScrollingTemplate !== true && (root.isHovered || effectiveAuto))
                    enabled: !globalAuto
                    iconName: effectiveAuto ? "window" : "windowNew"
                    iconSize: Metrics.iconSmall
                    color: effectiveAuto ? Theme.accent : Theme.muted
                    text: PlacementI18n.i18n("Auto-assign layout")
                    onClicked: {
                        if (root.modelData)
                            root.library.setAutoAssign(root.modelData.id, !perLayoutAuto);
                    }

                    Style.ToolTip {
                        delay: 500
                        visible: autoAssignButton.hovered
                        text: autoAssignButton.tooltipText()
                    }
                }

                IconButton {
                    id: visibilityButton

                    objectName: "visibilityButton"
                    focusPolicy: Qt.NoFocus
                    activeFocusOnTab: false
                    width: Metrics.iconSmall + Metrics.space8
                    height: width
                    visible: Boolean(root.modelData && root.modelData.isScrollingTemplate !== true && (root.isHovered || root.modelData.hiddenFromSelector === true))
                    iconName: root.modelData && root.modelData.hiddenFromSelector ? "eyeOff" : "eye"
                    iconSize: Metrics.iconSmall
                    color: root.modelData && root.modelData.hiddenFromSelector ? Theme.muted : Theme.text
                    text: PlacementI18n.i18n("Toggle layout visibility")
                    onClicked: {
                        if (root.modelData)
                            root.library.setHidden(root.modelData.id, !root.modelData.hiddenFromSelector);
                    }

                    Style.ToolTip {
                        delay: 500
                        visible: visibilityButton.hovered
                        text: root.modelData && root.modelData.hiddenFromSelector ? PlacementI18n.i18n("Hidden from zone selector. Click to show.") : PlacementI18n.i18n("Visible in zone selector. Click to hide.")
                    }
                }
            }
        }

        // Info footer row: zone/width count + optional "In use" status badge.
        Row {
            id: infoRow

            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: Metrics.space6

            Text {
                id: countLabel

                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, Math.max(0, infoRow.parent.width - (inUseLabel.visible ? inUseLabel.implicitWidth + infoRow.spacing : 0)))
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                text: root._countText
                textFormat: Text.PlainText
                color: Theme.muted
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textCaption
                font.weight: Metrics.weightBody
            }

            Text {
                id: inUseLabel

                objectName: "inUseLabel"
                anchors.verticalCenter: parent.verticalCenter
                visible: root.isInUse
                text: PlacementI18n.i18nc("@info:status the layout card runs on a screen", "In use")
                textFormat: Text.PlainText
                color: Theme.accent
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textCaption
                font.weight: Metrics.weightStrong
                Accessible.ignored: true

                MouseArea {
                    id: inUseMA

                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.NoButton
                }

                Style.ToolTip {
                    delay: 500
                    visible: inUseMA.containsMouse && inUseLabel.visible
                    text: root.inUseText
                }
            }
        }
    }
}
