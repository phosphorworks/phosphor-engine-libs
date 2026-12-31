// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

/**
 * @brief The Monitor State dashboard's per-mode preview card.
 *
 * Draws the selected screen's active placement preview (snapping layout,
 * tiling algorithm, or live scrolling strip) on Phosphor.Design's LayoutPreview
 * with true screen aspect ratio, a settled _sized guard, and an inline empty
 * state for unassigned or empty scrolling strips. Pure view: inputs come from
 * `view` and `page`, and nothing here writes state.
 */
Item {
    id: previews

    /// The page's stateView item (local mode/layout/algorithm state, the
    /// strip zones and the preview sizing constants).
    required property var view
    /// The page root (layout lookup helpers, the layout bridge and the
    /// selected screen's aspect ratio).
    required property var page

    readonly property var _snappingLayout: {
        if (previews.view.currentLayout)
            return previews.view.currentLayout;

        if (previews.view.localLayoutCleared) {
            if (previews.page._layoutBridge.defaultLayoutId === previews.page._noLayoutToken) {
                return {
                    "displayName": PlacementI18n.i18nc("the explicit no-layout choice", "None"),
                    "zones": []
                };
            }
            const fallback = previews.page._findLayout(previews.page._layoutBridge.defaultLayoutId);
            if (fallback)
                return fallback;
        }
        if (previews.view.localLayoutId === previews.page._noLayoutToken) {
            return {
                "displayName": PlacementI18n.i18nc("the explicit no-layout choice", "None"),
                "zones": []
            };
        }
        return {
            "displayName": (previews.view.screenState && previews.view.screenState.layoutName) || PlacementI18n.i18n("Default"),
            "zones": []
        };
    }

    readonly property var _tilingLayout: {
        const found = previews.page._findLayout(previews.page._autotilePrefix + previews.view.localAlgorithmId);
        if (found)
            return found;

        if (previews.view.localAlgorithmCleared) {
            if (previews.page._layoutBridge.defaultAutotileAlgorithm === previews.page._noLayoutToken) {
                return {
                    "displayName": PlacementI18n.i18nc("no tiling algorithm is set", "None"),
                    "category": 1,
                    "zones": []
                };
            }
            const fallback = previews.page._findLayout(previews.page._autotilePrefix + previews.page._layoutBridge.defaultAutotileAlgorithm);
            if (fallback)
                return fallback;
        }
        if (previews.view.localAlgorithmId === previews.page._noLayoutToken) {
            return {
                "displayName": PlacementI18n.i18nc("no tiling algorithm is set", "None"),
                "category": 1,
                "zones": []
            };
        }
        return {
            "displayName": (previews.view.screenState && previews.view.screenState.algorithmName) || previews.view.localAlgorithmId || PlacementI18n.i18n("Default"),
            "category": 1,
            "zones": []
        };
    }

    readonly property string _activeDisplayName: {
        if (previews.view.isScrolling)
            return previews.view.scrollingTemplateName.length > 0 ? previews.view.scrollingTemplateName : PlacementI18n.i18nc("tiling mode name", "Scrolling");
        if (previews.view.isTiling)
            return (previews._tilingLayout && previews._tilingLayout.displayName) || PlacementI18n.i18n("Unnamed");
        return (previews._snappingLayout && previews._snappingLayout.displayName) || PlacementI18n.i18n("Unnamed");
    }

    readonly property string _modeBadgeText: {
        if (previews.view.isScrolling)
            return PlacementI18n.i18nc("tiling mode name", "Scrolling");
        if (previews.view.isTiling)
            return PlacementI18n.i18nc("layout category badge", "Dynamic");
        const layout = previews._snappingLayout;
        if (layout && (layout.autoAssign === true || previews.page._layoutBridge.autoAssignAllLayouts))
            return PlacementI18n.i18nc("layout category badge", "Automatic");
        return PlacementI18n.i18nc("layout category badge", "Manual");
    }

    readonly property int _scrollingWindowCount: {
        let total = 0;
        const zones = previews.view.scrollingStripZones || [];
        for (let i = 0; i < zones.length; ++i)
            total += Math.max(1, zones[i].tabCount || 0);
        return total;
    }

    readonly property var _activeZones: {
        if (previews.view.isScrolling)
            return previews.view.scrollingEmptyCaption === "" ? (previews.view.scrollingStripZones || []) : [];
        if (previews.view.isTiling)
            return (previews._tilingLayout && previews._tilingLayout.zones) || [];
        return (previews._snappingLayout && previews._snappingLayout.zones) || [];
    }

    readonly property bool _hideZoneNumbers: {
        if (previews.view.isScrolling)
            return false;
        const layout = previews.view.isTiling ? previews._tilingLayout : previews._snappingLayout;
        return layout !== null && layout !== undefined && layout.zoneNumberDisplay === "none";
    }

    readonly property var _activeWindows: {
        const zones = previews._activeZones;
        const out = [];
        for (let i = 0; i < zones.length; ++i) {
            const z = zones[i];
            const g = z.relativeGeometry || ({});
            const x = z.x !== undefined ? Number(z.x) : Number(g.x || 0);
            const y = z.y !== undefined ? Number(z.y) : Number(g.y || 0);
            const w = z.width !== undefined ? Number(z.width) : Number(g.width || 0);
            const h = z.height !== undefined ? Number(z.height) : Number(g.height || 0);
            if (!(w > 0 && h > 0))
                continue;
            const num = z.zoneNumber !== undefined && z.zoneNumber > 0 ? z.zoneNumber : (i + 1);
            out.push({
                "x": x,
                "y": y,
                "w": w,
                "h": h,
                "label": previews._hideZoneNumbers ? "" : String(num),
                "focused": i === 0
            });
        }
        return out;
    }

    readonly property real _aspectRatio: {
        if (previews.page._selectedScreenAspectRatio > 0)
            return previews.page._selectedScreenAspectRatio;
        const layout = previews.view.isTiling ? previews._tilingLayout : previews._snappingLayout;
        const cls = layout ? (layout.aspectRatioClass || "any") : "any";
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
            return (layout && layout.referenceAspectRatio > 0) ? layout.referenceAspectRatio : (16 / 9);
        }
    }

    readonly property real _boxWidth: {
        const maxW = Math.max(120, Math.min(previews.view._previewMaxWidth, previews.width > 0 ? previews.width - 2 * Metrics.padCard : previews.view._previewMaxWidth));
        const targetW = previews.view._previewHeight * previews._aspectRatio;
        return Math.max(96, Math.min(maxW, Math.round(targetW)));
    }
    readonly property real _boxHeight: Math.max(80, Math.min(previews.view._previewHeight, Math.round(previews._boxWidth / Math.max(0.25, previews._aspectRatio))))

    readonly property string _accessibleName: {
        if (previews.view.isScrolling) {
            switch (previews.view.scrollingEmptyReason) {
            case "daemon":
                return PlacementI18n.i18nc("accessible name of the scrolling strip preview", "Scrolling strip preview, the daemon is not running");
            case "staged":
                return PlacementI18n.i18nc("accessible name of the scrolling strip preview", "Scrolling strip preview, apply to start scrolling on this screen");
            case "empty":
                return PlacementI18n.i18nc("accessible name of the scrolling strip preview", "Scrolling strip preview, no windows on the strip yet");
            default:
                return previews._scrollingWindowCount === 1 ? PlacementI18n.i18nc("accessible name of the scrolling strip preview", "Scrolling strip preview with 1 window") : PlacementI18n.i18nc("accessible name of the scrolling strip preview", "Scrolling strip preview with %1 windows", previews._scrollingWindowCount);
            }
        }
        if (previews.view.isTiling) {
            const name = previews._tilingLayout ? (previews._tilingLayout.displayName || "") : "";
            return name ? PlacementI18n.i18nc("accessible name of the tiling preview; %1 is the algorithm name", "Tiling algorithm preview, %1", name) : PlacementI18n.i18nc("accessible name of the tiling preview when no algorithm name is known", "Tiling algorithm preview");
        }
        const name = previews._snappingLayout ? (previews._snappingLayout.displayName || "") : "";
        return name ? PlacementI18n.i18nc("accessible name of the layout preview; %1 is the layout name", "Snapping layout preview, %1", name) : PlacementI18n.i18nc("accessible name of the layout preview when no layout name is known", "Snapping layout preview");
    }

    implicitWidth: previewCard.implicitWidth
    implicitHeight: previewCard.implicitHeight

    Accessible.role: Accessible.Graphic
    Accessible.name: previews._accessibleName

    Rectangle {
        id: previewCard

        objectName: "monitorModePreviewCard"
        anchors.horizontalCenter: parent.horizontalCenter
        implicitWidth: Math.min(parent.width > 0 ? parent.width : previews._boxWidth + 2 * Metrics.padCard, previews._boxWidth + 2 * Metrics.padCard)
        implicitHeight: cardColumn.implicitHeight + 2 * Metrics.padCard
        width: implicitWidth
        height: implicitHeight
        radius: Metrics.radiusCard
        color: Theme.card
        border.width: Metrics.lineWidth
        border.color: Theme.line

        Column {
            id: cardColumn

            x: Metrics.padCard
            y: Metrics.padCard
            width: Math.max(0, previewCard.width - 2 * Metrics.padCard)
            spacing: Metrics.space12

            Rectangle {
                id: previewWell

                objectName: "monitorModePreviewWell"
                anchors.horizontalCenter: parent.horizontalCenter
                width: Math.min(parent.width, previews._boxWidth)
                height: previews._boxHeight
                radius: Metrics.radiusInner
                color: Theme.desktop
                border.width: Metrics.lineWidth
                border.color: Theme.line

                LayoutPreview {
                    id: previewCanvas

                    readonly property bool _sized: width > 0 && height > 0
                    readonly property bool _vertical: axis === "vertical"
                    readonly property real _padX: axis !== "" && !_vertical ? Metrics.space12 : Metrics.space6
                    readonly property real _padY: axis !== "" && _vertical ? Metrics.space12 : Metrics.space6

                    objectName: "monitorModePreviewCanvas"
                    x: _padX
                    y: _padY
                    width: Math.max(0, previewWell.width - 2 * _padX)
                    height: Math.max(0, previewWell.height - 2 * _padY)
                    visible: previews._activeWindows.length > 0
                    axis: previews.view.isScrolling ? (previews.view.stripVertical ? "vertical" : "horizontal") : ""
                    windowColor: Theme.field
                    windows: _sized ? previews._activeWindows : []
                }

                Column {
                    id: emptyState

                    objectName: "monitorModePreviewEmpty"
                    anchors.centerIn: parent
                    width: Math.max(0, previewWell.width - 2 * Metrics.space16)
                    spacing: Metrics.space6
                    visible: previews._activeWindows.length === 0

                    Icon {
                        anchors.horizontalCenter: parent.horizontalCenter
                        name: previews.view.isScrolling ? (previews.view.stripVertical ? "arrowDown" : "arrowRight") : (previews.view.isTiling ? "tiling" : "zones")
                        size: Metrics.iconLarge
                        color: Theme.muted
                    }

                    Text {
                        objectName: "monitorModePreviewEmptyText"
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        text: previews.view.isScrolling && previews.view.scrollingEmptyCaption !== "" ? previews.view.scrollingEmptyCaption : previews._activeDisplayName
                        textFormat: Text.PlainText
                        color: Theme.muted
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textLabel
                        font.weight: Metrics.weightBody
                    }
                }
            }

            Item {
                width: parent.width
                height: Math.max(previewTitle.implicitHeight, modeChip.implicitHeight)

                Text {
                    id: previewTitle

                    objectName: "monitorModePreviewTitle"
                    anchors.left: parent.left
                    anchors.right: modeChip.left
                    anchors.rightMargin: Metrics.space8
                    anchors.verticalCenter: parent.verticalCenter
                    elide: Text.ElideRight
                    text: previews._activeDisplayName
                    textFormat: Text.PlainText
                    color: Theme.text
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textRow
                    font.weight: Metrics.weightStrong
                }

                Chip {
                    id: modeChip

                    objectName: "monitorModePreviewChip"
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    text: previews._modeBadgeText
                    tone: "accent"
                }
            }
        }
    }
}
