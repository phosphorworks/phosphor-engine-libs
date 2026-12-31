// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import org.phosphor.placementsettings

// Appearance → Overlays → Layouts: zone-overlay shader assignments.
// Edits the OverlayShaderTree through the overlays part: one always-present
// global-default card (path "") followed by one override card per layout.
Item {
    id: page

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property var bridge: page.controller ? page.controller.parts.overlays : null

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    // ListModel rather than a plain array so unrelated cards keep their
    // delegate and per-card latch/collapse state across incremental updates.
    ListModel {
        id: layoutModel
    }

    function _refreshLayouts(): void {
        const next = page.bridge ? page.bridge.assignableLayouts() : [];
        let i = 0;
        while (i < next.length) {
            if (i >= layoutModel.count) {
                layoutModel.append(next[i]);
                i++;
                continue;
            }
            if (layoutModel.get(i).id === next[i].id) {
                const row = layoutModel.get(i);
                if (row.name !== next[i].name || row.missing !== next[i].missing)
                    layoutModel.set(i, next[i]);
                i++;
                continue;
            }
            let stillThere = false;
            for (let j = i + 1; j < next.length; j++) {
                if (next[j].id === layoutModel.get(i).id) {
                    stillThere = true;
                    break;
                }
            }
            if (stillThere)
                layoutModel.insert(i, next[i]);
            else
                layoutModel.remove(i);
        }
        while (layoutModel.count > next.length)
            layoutModel.remove(layoutModel.count - 1);
    }

    Component.onCompleted: page._refreshLayouts()

    Connections {
        target: page.bridge

        function onShaderProfileChanged() {
            page._refreshLayouts();
        }
    }

    SettingsFlickable {
        id: scroller

        anchors.fill: parent
        contentWidth: width
        naturalContentHeight: col.implicitHeight + 2 * Metrics.pageMargin

        Column {
            id: col

            x: scroller.centeredContentX
            y: Metrics.space8
            width: scroller.centeredContentWidth
            spacing: Metrics.gapSection

            InlineMessage {
                objectName: "overlaysAssignmentsBanner"
                width: parent.width
                kind: "info"
                text: PlacementI18n.i18nc("@info banner on the overlay shader assignments page", "The global default applies to every layout. Each layout card can override it. To install more packs, go to the Library's Shaders page.")
            }

            OverlayShaderAssignmentCard {
                objectName: "globalDefaultShaderCard"
                width: parent.width
                controller: page.controller
                assignmentPath: ""
                cardLabel: PlacementI18n.i18n("Global default")
                isBaseline: true
            }

            Repeater {
                id: layoutCardsRepeater

                model: layoutModel

                OverlayShaderAssignmentCard {
                    required property var model

                    objectName: "layoutShaderCard_" + model.id
                    width: col.width
                    controller: page.controller
                    assignmentPath: model.id
                    cardLabel: model.missing ? page.bridge.absentLayoutLabel(model.id) : (model.name.length > 0 ? model.name : PlacementI18n.i18n("Unnamed Layout"))
                }
            }
        }
    }
}
