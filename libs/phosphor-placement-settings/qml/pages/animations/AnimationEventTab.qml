// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import "../../js/SearchAnchorHelpers.js" as SearchAnchors
import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

// A tab of Transitions or Motion: the values for all events of one kind, and a row for each event.
Column {
    id: root

    required property QtObject controller
    // The SettingsFlickable of the page. A search opens a row through it.
    required property QtObject anchorHost
    property bool tabActive: true

    // The event whose values the others have, as { eventPath, eventLabel }. Without it, the tab has only rows.
    property var group: null
    // The text of a row that has the values of the group.
    property string sameText: PlacementI18n.i18nc("@info an animation event has the values of the General page", "Same as general")
    // Each as { eventPath, eventLabel, sameText, samePath }. The last two are only for an event that has its values from
    // another event than the group.
    property var events: []

    readonly property var _eventLabels: {
        const labels = {};
        for (const entry of root.group ? [root.group].concat(root.events) : root.events)
            labels[entry.eventPath] = entry.eventLabel;
        return labels;
    }
    property bool _everActive: false

    width: parent ? parent.width : implicitWidth
    spacing: Metrics.gapSection
    onTabActiveChanged: root._everActive = root._everActive || root.tabActive
    Component.onCompleted: root._everActive = root.tabActive

    // The place where a search for the event goes.
    component Anchor: QtObject {
        id: anchor

        required property Item target
        required property string path

        // Later, because a search that waits for this place opens its tab at once.
        Component.onCompleted: Qt.callLater(() => {
            if (anchor && root && root.anchorHost && root.anchorHost.searchAnchorsClosed !== true)
                root.anchorHost.registerSearchAnchor(anchor.path, anchor.target);
        })
        Component.onDestruction: {
            if (root.anchorHost)
                SearchAnchors.unregisterAnchor(root.anchorHost, anchor.path, anchor.target);
        }
    }

    SettingSection {
        id: groupSection

        readonly property string eventPath: root.group ? root.group.eventPath : ""
        readonly property AnimationEventState event: groupReader.item as AnimationEventState
        readonly property Anchor anchor: Anchor {
            target: groupSection
            path: groupSection.eventPath
        }

        objectName: "animationEventGroup_" + groupSection.eventPath
        width: parent.width
        visible: root.group !== null
        text: root.group ? root.group.eventLabel : ""

        SettingGroup {
            width: parent.width

            Loader {
                id: groupReader

                active: root.group !== null && root._everActive
                visible: false
                sourceComponent: AnimationEventState {
                    eventPath: root.group.eventPath
                    eventLabel: root.group.eventLabel
                    shaders: root.controller.parts.shaders
                    presets: root.controller.parts.presets
                }
            }

            Loader {
                width: parent.width
                active: groupSection.event !== null
                sourceComponent: AnimationEventRows {
                    event: groupSection.event
                    eventLabels: root._eventLabels
                }
            }
        }
    }

    SettingSection {
        width: parent.width
        visible: root.events.length > 0
        text: PlacementI18n.i18nc("@title:group the animation events", "Events")

        SettingGroup {
            width: parent.width

            Repeater {
                model: root.events

                AnimationEventRow {
                    id: row

                    required property var modelData
                    readonly property Anchor anchor: Anchor {
                        target: row
                        path: row.eventPath
                    }

                    text: modelData.eventLabel
                    eventPath: modelData.eventPath
                    sameText: modelData.sameText ?? root.sameText
                    samePath: modelData.samePath ?? (root.group ? root.group.eventPath : "global")
                    shaders: root.controller.parts.shaders
                    presets: root.controller.parts.presets
                    eventLabels: root._eventLabels
                    live: root._everActive
                }
            }
        }
    }
}
