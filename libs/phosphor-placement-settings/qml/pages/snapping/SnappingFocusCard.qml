// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Snapping Focus section shared by Snapping > Window > Behavior and
// Snapping > General (SimpleOnly).
SettingSection {
    id: card

    required property QtObject controller
    property Item scroller: null

    readonly property string searchAnchor: "focus"
    readonly property QtObject _values: card.controller ? card.controller.values : null
    property int _rev: 0

    objectName: "sectionFocus"
    text: PlacementI18n.i18n("Focus")

    Component.onCompleted: {
        if (card.scroller)
            card.scroller.registerSearchAnchor(card.searchAnchor, card);
    }
    Component.onDestruction: {
        if (card.scroller)
            card.scroller.unregisterSearchAnchor(card.searchAnchor, card);
    }

    function _boolValue(anchor: string): bool {
        void card._rev;
        return card._values ? Boolean(card._values[anchor]) : false;
    }

    function _isModified(anchor: string): bool {
        void card._rev;
        if (!card.controller || !card._values)
            return false;
        const meta = card.controller.meta(anchor);
        if (!meta || meta.defaultValue === undefined)
            return false;
        return Boolean(card._values[anchor]) !== Boolean(meta.defaultValue);
    }

    function _setValue(anchor: string, value: bool): void {
        if (card._values)
            card._values[anchor] = value;
    }

    function _reset(anchor: string): void {
        if (card.controller)
            card.controller.resetAnchors([anchor]);
    }

    Connections {
        target: card.controller

        function onChanged() {
            card._rev = card._rev + 1;
        }
    }

    SettingGroup {
        width: parent.width

        SettingRow {
            id: focusNewWindowsRow

            readonly property string searchAnchor: "focusNewWindows"

            objectName: "row_focusNewWindows"
            text: PlacementI18n.i18n("Focus new windows")
            modified: card._isModified(searchAnchor)
            onReset: card._reset(searchAnchor)

            Component.onCompleted: {
                if (card.scroller)
                    card.scroller.registerSearchAnchor(searchAnchor, focusNewWindowsRow);
            }
            Component.onDestruction: {
                if (card.scroller)
                    card.scroller.unregisterSearchAnchor(searchAnchor, focusNewWindowsRow);
            }

            Style.Switch {
                id: focusNewWindowsSwitch

                objectName: "focusNewWindowsSwitch"
                Accessible.name: PlacementI18n.i18n("Focus newly placed windows")
                onToggled: card._setValue("focusNewWindows", checked)

                Binding {
                    target: focusNewWindowsSwitch
                    property: "checked"
                    value: card._boolValue("focusNewWindows")
                    restoreMode: Binding.RestoreNone
                }
            }
        }

        SettingRow {
            id: focusFollowsMouseRow

            readonly property string searchAnchor: "focusFollowsMouse"

            objectName: "row_focusFollowsMouse"
            text: PlacementI18n.i18n("Focus follows mouse")
            modified: card._isModified(searchAnchor)
            onReset: card._reset(searchAnchor)

            Component.onCompleted: {
                if (card.scroller)
                    card.scroller.registerSearchAnchor(searchAnchor, focusFollowsMouseRow);
            }
            Component.onDestruction: {
                if (card.scroller)
                    card.scroller.unregisterSearchAnchor(searchAnchor, focusFollowsMouseRow);
            }

            Style.Switch {
                id: focusFollowsMouseSwitch

                objectName: "focusFollowsMouseSwitch"
                Accessible.name: PlacementI18n.i18n("Snapped window focus follows mouse pointer")
                onToggled: card._setValue("focusFollowsMouse", checked)

                Binding {
                    target: focusFollowsMouseSwitch
                    property: "checked"
                    value: card._boolValue("focusFollowsMouse")
                    restoreMode: Binding.RestoreNone
                }
            }
        }
    }
}
