// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import org.phosphor.placementsettings

// One animation event in a list. The closed row shows the values of the event, or that it has those of the group.
ExpandRow {
    id: root

    required property string eventPath
    // The text for an event that plays the same as `samePath`, for example "Same as all windows".
    required property string sameText
    required property string samePath
    required property QtObject shaders
    required property QtObject presets
    property var eventLabels: ({})
    // False until the tab shows. The row then reads the event.
    property bool live: true

    readonly property AnimationEventState event: reader.item as AnimationEventState
    readonly property bool own: root.event !== null && (Object.keys(root.event._primaryRaw).length > 0 || (root.event._shaderLegSupported && root.event._storesShaderOverride))
    // An event can have another pack or curve without a value of its own: some events have a built-in pack, and a file
    // can have values for an event that no row shows.
    readonly property bool same: {
        void (root._treeRev);
        return root.event !== null && !root.own && root.shaders.playsSame(root.eventPath, root.samePath);
    }
    readonly property string summary: {
        if (root.event === null)
            return "";
        if (root.same)
            return root.sameText;
        const parts = [Curves.label(root.event.currentCurveString)];
        if (root.event.currentTimingMode === CurvePresets.timingModeEasing)
            parts.push(PlacementI18n.i18n("%1 ms", root.event.currentDuration));
        if (root.event._shaderLegSupported)
            parts.push(root._packName());
        return parts.join(", ");
    }

    // Counts the changes of what the events play. A drag sends many, and one count for each turn is enough.
    property int _treeRev: 0
    property bool _everLive: false
    property bool _everOpen: false

    function _countChange(): void {
        if (root)
            root._treeRev++;
    }

    Connections {
        target: root.shaders
        enabled: root._everLive

        function onOverrideChanged(path) {
            Qt.callLater(root._countChange);
        }
        function onShaderProfileChanged(path) {
            Qt.callLater(root._countChange);
        }
        function onShaderEffectsChanged() {
            Qt.callLater(root._countChange);
        }
    }

    Connections {
        target: PlacementContext.settings
        enabled: root._everLive

        function onAnimationDurationChanged() {
            Qt.callLater(root._countChange);
        }
        function onAnimationEasingCurveChanged() {
            Qt.callLater(root._countChange);
        }
        function onAnimationMinDistanceChanged() {
            Qt.callLater(root._countChange);
        }
        function onAnimationSequenceModeChanged() {
            Qt.callLater(root._countChange);
        }
        function onAnimationStaggerIntervalChanged() {
            Qt.callLater(root._countChange);
        }
    }

    function _packName(): string {
        void (root.event._shaderRegistryRev);
        const id = root.event.currentShaderEffectId;
        if (id === "")
            return PlacementI18n.i18nc("@item:inlistbox no shader pack", "None");
        const pack = root.shaders.availableShaderEffectsForPath(root.eventPath).find(candidate => candidate.id === id);
        return pack ? String(pack.name || id) : PlacementI18n.i18nc("@info item missing", "(missing: %1)", id);
    }

    objectName: "animationEventRow_" + root.eventPath
    // The button of the row tells its name and if it is open. The summary is not a part of the button.
    Accessible.role: Accessible.Grouping
    Accessible.name: root.text
    Accessible.description: root.summary
    onLiveChanged: root._everLive = root._everLive || root.live
    onExpandedChanged: root._everOpen = root._everOpen || root.expanded
    Component.onCompleted: {
        root._everLive = root.live;
        root._everOpen = root.expanded;
    }

    trailing: Text {
        objectName: "eventSummary"
        width: Math.min(implicitWidth, root.width * 0.6)
        text: root.summary
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: root.own ? Theme.text : Theme.muted
        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textLabel
        font.weight: Metrics.weightBody
    }

    Loader {
        id: reader

        active: root._everLive
        visible: false
        sourceComponent: AnimationEventState {
            eventPath: root.eventPath
            eventLabel: root.text
            shaders: root.shaders
            presets: root.presets
        }
    }

    Loader {
        width: parent.width
        active: root._everOpen && root.event !== null
        sourceComponent: AnimationEventRows {
            event: root.event
            eventLabels: root.eventLabels
        }
    }
}
