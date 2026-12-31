// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import "../../js/AlgorithmCapabilities.js" as AlgoCaps

// Visual preview of autotiling algorithm layouts. Calls the C++ algorithm
// registry via appSettings.generateAlgorithmPreview() and renders the zones
// using Phosphor.Design.LayoutPreview.
Item {
    id: root

    // Settings or AlgorithmCatalog reference exposing availableAlgorithms and
    // generateAlgorithmPreview().
    required property var appSettings
    property string algorithmId: ""
    property int windowCount: 4
    property real splitRatio: 0.6
    property int masterCount: 1
    property var customParams: ({})
    property var zones: []
    property string zoneNumberDisplay: "all"

    property var _cachedAlgos: root.appSettings ? (root.appSettings.availableAlgorithms || []) : []
    readonly property var _currentAlgoCapabilities: AlgoCaps.capabilitiesFor(root._cachedAlgos, root.algorithmId)
    readonly property bool _currentAlgoSupportsMasterCount: AlgoCaps.supportsMasterCount(root._currentAlgoCapabilities)
    readonly property bool _currentAlgoProducesOverlappingZones: AlgoCaps.producesOverlappingZones(root._currentAlgoCapabilities)

    readonly property var _previewWindows: {
        const list = root.zones || [];
        const out = [];
        const showMaster = root._currentAlgoSupportsMasterCount && root.algorithmId !== "";
        for (let i = 0; i < list.length; ++i) {
            const z = list[i];
            if (!z)
                continue;
            const rel = z.relativeGeometry || z;
            const x = Number(rel.x ?? 0);
            const y = Number(rel.y ?? 0);
            const w = Number(rel.width ?? rel.w ?? 0);
            const h = Number(rel.height ?? rel.h ?? 0);
            if (!isFinite(w) || !isFinite(h) || w <= 0 || h <= 0)
                continue;
            let label = "";
            const zoneNum = z.zoneNumber !== undefined ? String(z.zoneNumber) : String(i + 1);
            if (root.zoneNumberDisplay === "none")
                label = "";
            else if (root.zoneNumberDisplay === "firstAndLast")
                label = (i === 0 || i === list.length - 1) ? zoneNum : "";
            else
                label = zoneNum;
            out.push({
                "x": x,
                "y": y,
                "w": w,
                "h": h,
                "label": label,
                "focused": showMaster && i < root.masterCount
            });
        }
        return out;
    }

    function recalcZones(): void {
        if (!root.appSettings) {
            root.zones = [];
            return;
        }
        if (root.algorithmId !== "") {
            root.zones = root.appSettings.generateAlgorithmPreview(root.algorithmId, root.windowCount, root.splitRatio, root.masterCount, root.customParams);
            if (root.zones.length === 0 && root.windowCount > 0)
                root.zones = root.appSettings.generateAlgorithmPreview(root.algorithmId, root.windowCount, root.splitRatio, root.masterCount, root.customParams);
        } else {
            root.zones = [];
        }
    }

    onAlgorithmIdChanged: recalcTimer.restart()
    onWindowCountChanged: recalcTimer.restart()
    onSplitRatioChanged: recalcTimer.restart()
    onMasterCountChanged: recalcTimer.restart()
    onCustomParamsChanged: recalcTimer.restart()
    Component.onCompleted: recalcTimer.start()

    Connections {
        target: root.appSettings

        function onAvailableAlgorithmsChanged() {
            recalcTimer.restart();
        }
    }

    Timer {
        id: recalcTimer

        interval: 16
        onTriggered: root.recalcZones()
    }

    LayoutPreview {
        id: layoutPreview

        readonly property bool _sized: width > 0 && height > 0

        objectName: "algorithmLayoutPreview"
        anchors.fill: parent
        gap: root._currentAlgoProducesOverlappingZones ? 0 : (width < 60 ? 1 : Metrics.space2)
        windowColor: Theme.field
        windows: layoutPreview._sized ? root._previewWindows : []
    }
}
