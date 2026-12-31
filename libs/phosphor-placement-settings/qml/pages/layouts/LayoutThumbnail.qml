// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Thumbnail preview of a layout, autotile algorithm, or scrolling template.
// Computes a preview box at the layout's intended aspect ratio (16:9, 21:9,
// 32:9, 9:16, or the target screen's ratio) and renders the zone diagram with
// LayoutPreview plus the name and badge row below it.
Item {
    id: root

    required property var layout
    property bool isActive: false
    property bool isSelected: false
    property bool isHovered: false
    property bool globalAutoAssign: false
    property string fontFamily: ""
    property real fontSizeScale: 1
    property int fontWeight: Font.DemiBold
    property bool fontItalic: false
    property bool fontUnderline: false
    property bool fontStrikeout: false
    property int minZoneSize: 8
    property string stripAxisHint: "none"
    property string stripEmptyCaption: ""
    property real screenAspectRatio: 0

    readonly property real fallbackAspectRatio: screenAspectRatio > 0 ? screenAspectRatio : ((Screen.width > 0 && Screen.height > 0) ? (Screen.width / Screen.height) : (16 / 9))
    readonly property real layoutAspectRatio: {
        if (root.screenAspectRatio > 0)
            return root.screenAspectRatio;

        const cls = root.layout ? String(root.layout.aspectRatioClass || "any") : "any";
        switch (cls) {
        case "standard":
            return 16 / 9;
        case "ultrawide":
            return 21 / 9;
        case "super-ultrawide":
            return 32 / 9;
        case "portrait":
            return 9 / 16;
        default:
            {
                const refAR = root.layout ? Number(root.layout.referenceAspectRatio || 0) : 0;
                return refAR > 0 ? refAR : root.fallbackAspectRatio;
            }
        }
    }

    property real fitWidth: 0
    property real fitHeight: 0
    readonly property bool _fitMode: fitWidth > 0 && fitHeight > 0
    readonly property real _sidePadding: Metrics.space16
    readonly property real _verticalChrome: Metrics.space48
    readonly property real _fitBaseHeight: Math.max(Metrics.space16, Math.min(fitHeight - _verticalChrome, (fitWidth - _sidePadding * 2) / Math.max(0.1, layoutAspectRatio)))
    property real baseHeight: _fitMode ? _fitBaseHeight : 144
    readonly property real calculatedWidth: baseHeight * layoutAspectRatio
    property real minThumbnailWidth: 80
    property real maxThumbnailWidth: 416
    readonly property real _fitWidthBudget: Math.max(1, fitWidth - _sidePadding * 2)
    readonly property real previewBoxWidth: {
        if (_fitMode)
            return Math.min(calculatedWidth, maxThumbnailWidth, _fitWidthBudget);
        return Math.max(minThumbnailWidth, Math.min(calculatedWidth, maxThumbnailWidth));
    }
    readonly property real previewBoxHeight: previewBoxWidth / Math.max(0.1, layoutAspectRatio)

    readonly property var _data: root.layout || ({})
    readonly property string _displayName: {
        const name = root._data.displayName;
        return (name && String(name).length > 0) ? String(name) : PlacementI18n.i18n("Unnamed");
    }
    readonly property int _category: {
        if (root._data.isScrollingTemplate === true)
            return 2;
        if (root._data.category !== undefined)
            return Number(root._data.category);
        if (root._data.isAutotile === true)
            return 1;
        return 0;
    }
    readonly property bool _effectiveAutoAssign: root._data.autoAssign === true || root.globalAutoAssign
    readonly property string _categoryLabel: {
        if (root._category === 1)
            return PlacementI18n.i18nc("@label:badge", "Dynamic");
        if (root._category === 2)
            return PlacementI18n.i18nc("@label:badge", "Template");
        return root._effectiveAutoAssign ? PlacementI18n.i18nc("@label:badge", "Auto") : PlacementI18n.i18nc("@label:badge", "Manual");
    }
    readonly property bool _categoryAccent: root._category === 1 || root._category === 2 || root._effectiveAutoAssign
    readonly property string _aspectBadgeText: {
        const cls = String(root._data.aspectRatioClass || "any");
        if (cls === "standard")
            return "16:9";
        if (cls === "ultrawide")
            return "21:9";
        if (cls === "super-ultrawide")
            return "32:9";
        if (cls === "portrait")
            return "9:16";
        return "";
    }
    readonly property bool _hasCapabilities: root._data.supportsMemory === true || root._data.reflowsOnResize === true || root._data.supportsScriptState === true || root._data.supportsSingleWindow === true || root._data.reflowsOnFocus === true
    readonly property var _previewWindows: root._buildPreviewWindows(root._data, root.isActive || root.isSelected || root.isHovered)

    function _buildPreviewWindows(data: var, lit: bool): var {
        const zones = (data && data.zones) ? data.zones : [];
        const zoneNumDisplay = data ? String(data.zoneNumberDisplay || "all") : "all";
        const showNums = zoneNumDisplay !== "none";
        const out = [];
        for (let i = 0; i < zones.length; ++i) {
            const z = zones[i];
            if (!z)
                continue;
            const g = z.relativeGeometry || ({});
            const x = z.x !== undefined ? Number(z.x) : Number(g.x || 0);
            const y = z.y !== undefined ? Number(z.y) : Number(g.y || 0);
            const w = z.width !== undefined ? Number(z.width) : Number(g.width || 0);
            const h = z.height !== undefined ? Number(z.height) : Number(g.height || 0);
            const num = z.zoneNumber !== undefined ? z.zoneNumber : (i + 1);
            const showThisNum = showNums && (zoneNumDisplay !== "firstAndLast" || i === 0 || i === zones.length - 1);
            out.push({
                "x": x,
                "y": y,
                "w": w,
                "h": h,
                "label": showThisNum ? String(num) : "",
                "selected": lit
            });
        }
        return out;
    }

    implicitWidth: previewBoxWidth + _sidePadding * 2
    implicitHeight: previewBoxHeight + _verticalChrome
    Accessible.role: root.Accessible.name !== "" ? Accessible.Graphic : Accessible.Pane
    Accessible.name: root._displayName

    // Card tint background for active / selected / hovered states.
    Rectangle {
        id: stateSurface

        anchors.fill: parent
        radius: Metrics.radiusCard
        color: root.isActive ? Theme.tint(Theme.accent, 0.12) : (root.isSelected ? Theme.tint(Theme.accent, 0.1) : (root.isHovered ? Theme.hover : Theme.tint(Theme.hover, 0)))
        border.width: root.isActive ? Metrics.focusWidth : (root.isSelected ? Metrics.lineWidth : 0)
        border.color: root.isActive ? Theme.tint(Theme.accent, 0.5) : (root.isSelected ? Theme.tint(Theme.accent, 0.4) : Theme.tint(Theme.accent, 0))

        Behavior on color {
            Tint {}
        }

        Behavior on border.color {
            Tint {}
        }
    }

    // Preview well fitted to the layout's aspect ratio.
    Item {
        id: previewArea

        readonly property real layoutAR: {
            const cls = String(root._data.aspectRatioClass || "any");
            if (cls === "standard")
                return 16 / 9;
            if (cls === "ultrawide")
                return 21 / 9;
            if (cls === "super-ultrawide")
                return 32 / 9;
            if (cls === "portrait")
                return 9 / 16;
            return root.previewBoxHeight > 0 ? root.previewBoxWidth / root.previewBoxHeight : 16 / 9;
        }
        readonly property real boundsAR: root.previewBoxHeight > 0 ? root.previewBoxWidth / root.previewBoxHeight : 16 / 9
        readonly property real fittedWidth: layoutAR > boundsAR ? root.previewBoxWidth : Math.round(root.previewBoxHeight * layoutAR)
        readonly property real fittedHeight: layoutAR > boundsAR ? Math.round(root.previewBoxWidth / layoutAR) : root.previewBoxHeight

        anchors.top: parent.top
        anchors.topMargin: Metrics.space12
        anchors.horizontalCenter: parent.horizontalCenter
        width: root.previewBoxWidth
        height: root.previewBoxHeight

        Rectangle {
            id: previewWell

            anchors.centerIn: parent
            width: previewArea.fittedWidth
            height: previewArea.fittedHeight
            radius: Metrics.radiusInner
            color: Theme.desktop
            border.width: Metrics.lineWidth
            border.color: root.isActive ? Theme.accent : Theme.line

            Loader {
                id: zonePreviewLoader

                anchors.fill: parent
                anchors.margins: Metrics.space4
                active: root.stripEmptyCaption === "" && width >= 24 && height >= 24
                visible: root.stripEmptyCaption === ""

                sourceComponent: LayoutPreview {
                    anchors.fill: parent
                    windows: root._previewWindows
                    gap: Metrics.space2
                    windowColor: Theme.field
                    axis: (root.stripAxisHint === "horizontal" || root.stripAxisHint === "vertical") ? root.stripAxisHint : ""
                }
            }

            // Empty strip state shown in the well when stripEmptyCaption is non-empty.
            Item {
                id: stripEmptyState

                objectName: "stripEmptyState"
                readonly property string caption: root.stripEmptyCaption
                readonly property bool verticalAxis: root.stripAxisHint === "vertical"

                anchors.fill: parent
                anchors.margins: Metrics.space4
                clip: true
                visible: root.stripEmptyCaption !== ""

                Column {
                    anchors.centerIn: parent
                    width: parent.width - Metrics.space8
                    spacing: Metrics.space4

                    Icon {
                        anchors.horizontalCenter: parent.horizontalCenter
                        visible: stripEmptyState.height >= Metrics.iconSize + Metrics.lineCaption + Metrics.space8
                        name: stripEmptyState.verticalAxis ? "resizeV" : "resizeH"
                        size: Metrics.iconSmall
                        color: Theme.muted
                    }

                    Text {
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        text: stripEmptyState.caption
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        elide: Text.ElideRight
                        maximumLineCount: 2
                        color: Theme.muted
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textCaption
                        font.weight: Metrics.weightBody
                    }
                }
            }

            // Active check badge (top-right).
            Rectangle {
                id: activeBadge

                readonly property int badgeSize: Math.max(16, Math.min(22, Math.round(root.previewBoxWidth * 0.14)))

                anchors.right: parent.right
                anchors.top: parent.top
                anchors.rightMargin: Metrics.space4
                anchors.topMargin: Metrics.space4
                width: root.isActive ? badgeSize : 0
                height: root.isActive ? badgeSize : 0
                radius: badgeSize / 2
                color: Theme.accent
                opacity: root.isActive ? 1 : 0
                visible: opacity > 0
                z: 10

                Icon {
                    anchors.centerIn: parent
                    visible: root.isActive
                    name: "check"
                    size: Math.max(10, Math.round(activeBadge.badgeSize * 0.6))
                    color: Theme.ink
                }

                Behavior on opacity {
                    Fade {}
                }
            }
        }
    }

    // Name and badges row below the preview well.
    Row {
        id: nameLabelRow

        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: previewArea.bottom
        anchors.topMargin: Metrics.space8
        spacing: Metrics.space4

        Chip {
            id: categoryChip

            anchors.verticalCenter: parent.verticalCenter
            text: root._categoryLabel
            tone: root._categoryAccent ? "accent" : "neutral"
        }

        Row {
            id: capabilityRow

            anchors.verticalCenter: parent.verticalCenter
            visible: root._hasCapabilities
            spacing: Metrics.space2

            CapabilityMark {
                visible: root._data.supportsMemory === true
                markIcon: "save"
                accessibleLabel: PlacementI18n.i18n("Persistent algorithm")
                tipText: PlacementI18n.i18n("Remembers split positions across window changes")
            }

            CapabilityMark {
                visible: root._data.reflowsOnResize === true
                markIcon: "expand"
                accessibleLabel: PlacementI18n.i18n("Reflows")
                tipText: PlacementI18n.i18n("Reflows neighboring windows when you resize a tiled window")
            }

            CapabilityMark {
                visible: root._data.supportsScriptState === true
                markIcon: "code"
                accessibleLabel: PlacementI18n.i18n("Persistent script state")
                tipText: PlacementI18n.i18n("Remembers script-managed layout state across window changes")
            }

            CapabilityMark {
                visible: root._data.supportsSingleWindow === true
                markIcon: "window"
                accessibleLabel: PlacementI18n.i18n("Single-window layout")
                tipText: PlacementI18n.i18n("Lays out a single window itself instead of filling the screen")
            }

            CapabilityMark {
                visible: root._data.reflowsOnFocus === true
                markIcon: "eye"
                accessibleLabel: PlacementI18n.i18n("Follows focus")
                tipText: PlacementI18n.i18n("Rearranges to follow the focused window")
            }
        }

        Chip {
            id: aspectChip

            anchors.verticalCenter: parent.verticalCenter
            visible: root._aspectBadgeText !== ""
            text: root._aspectBadgeText
            tone: "neutral"
        }

        Text {
            id: nameLabel

            readonly property real badgesWidth: {
                let w = categoryChip.visible ? categoryChip.implicitWidth + nameLabelRow.spacing : 0;
                if (capabilityRow.visible)
                    w += capabilityRow.implicitWidth + nameLabelRow.spacing;
                if (aspectChip.visible)
                    w += aspectChip.implicitWidth + nameLabelRow.spacing;
                return w;
            }

            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, Math.max(0, root.width - Metrics.space16 - badgesWidth))
            text: root._displayName
            textFormat: Text.PlainText
            elide: Text.ElideRight
            maximumLineCount: 1
            color: root.isActive ? Theme.accent : (root.isSelected || root.isHovered ? Theme.text : Theme.muted)
            font.family: Metrics.fontUi
            font.pixelSize: Metrics.textBody
            font.weight: root.isActive ? Metrics.weightStrong : Metrics.weightBody

            Behavior on color {
                Tint {}
            }
        }
    }

    component CapabilityMark: Item {
        id: mark

        required property string markIcon
        required property string tipText
        required property string accessibleLabel

        width: Metrics.iconSmall
        height: Metrics.iconSmall
        Accessible.role: Accessible.Graphic
        Accessible.name: mark.accessibleLabel

        Icon {
            anchors.centerIn: parent
            name: mark.markIcon
            size: Metrics.iconSmall
            color: mark.markIcon === "expand" ? Theme.accent : Theme.muted
        }

        HoverHandler {
            id: markHover
        }

        Style.ToolTip {
            visible: markHover.hovered && mark.visible
            text: mark.tipText
            delay: 500
        }
    }
}
