// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Strip direction section hosting the per-monitor overridable axis sub-domain
// of scrolling settings. Shared by Scrolling > Window and the simple Scrolling
// page.
SettingSection {
    id: stripDirectionCard

    required property QtObject controller
    property Item scroller: null

    readonly property string searchAnchor: "stripDirection"
    readonly property QtObject _values: stripDirectionCard.controller ? stripDirectionCard.controller.values : null
    readonly property QtObject _scope: stripDirectionCard.controller && stripDirectionCard.controller.parts ? stripDirectionCard.controller.parts.scope : null
    readonly property QtObject _overrides: stripDirectionCard.controller && stripDirectionCard.controller.parts ? stripDirectionCard.controller.parts.overrides : null
    readonly property var _stripAxisOptions: stripDirectionCard.controller ? stripDirectionCard.controller.options("stripAxis") : []

    property int _rev: 0
    property var _perScreenOverrides: ({})
    property bool _hasAxisOverrides: false

    readonly property string _scopeScreenName: stripDirectionCard._scope ? String(stripDirectionCard._scope.scopeScreenName || "") : ""
    readonly property bool _isPerScreen: stripDirectionCard._scopeScreenName !== ""

    readonly property var _screenBarItems: {
        if (!stripDirectionCard._scope || !stripDirectionCard._scope.screens)
            return [];
        const raw = stripDirectionCard._scope.screens;
        const seen = {};
        const out = [];
        for (let i = 0; i < raw.length; ++i) {
            const entry = raw[i];
            if (!entry)
                continue;
            const nm = String(entry.name || "");
            const phys = stripDirectionCard._scope.physicalScreenId ? String(stripDirectionCard._scope.physicalScreenId(nm) || nm) : nm;
            if (phys === "" || seen[phys])
                continue;
            seen[phys] = true;
            const label = String(entry.connectorName || phys || nm);
            out.push({
                "id": phys,
                "label": label
            });
        }
        return out;
    }

    readonly property int _effectiveStripAxis: {
        void stripDirectionCard._rev;
        if (stripDirectionCard._scopeScreenName !== "" && stripDirectionCard._perScreenOverrides && stripDirectionCard._perScreenOverrides.hasOwnProperty("StripAxis"))
            return Math.round(Number(stripDirectionCard._perScreenOverrides.StripAxis));
        return stripDirectionCard._values && stripDirectionCard._values.stripAxis !== undefined ? Math.round(Number(stripDirectionCard._values.stripAxis)) : 0;
    }

    objectName: "sectionStripDirection"
    text: PlacementI18n.i18n("Strip direction")

    trailing: ScreenBar {
        id: stripAxisScreenBar

        objectName: "stripDirectionScreenBar"
        visible: stripDirectionCard._scope !== null
        screens: stripDirectionCard._screenBarItems
        currentScreen: stripDirectionCard._scopeScreenName
        currentScreenModified: stripDirectionCard._hasAxisOverrides
        label: PlacementI18n.i18n("Monitor scope")
        onScreenPicked: screenId => {
            if (stripDirectionCard._scope)
                stripDirectionCard._scope.scopeScreenName = screenId;
        }
        onResetScreenRequested: screenId => {
            if (stripDirectionCard._overrides)
                stripDirectionCard._overrides.clearOverrides(screenId, "axis");
        }
    }

    Component.onCompleted: {
        stripDirectionCard._reloadPerScreenOverrides();
        if (stripDirectionCard.scroller)
            stripDirectionCard.scroller.registerSearchAnchor(stripDirectionCard.searchAnchor, stripDirectionCard);
    }
    Component.onDestruction: {
        if (stripDirectionCard.scroller)
            stripDirectionCard.scroller.unregisterSearchAnchor(stripDirectionCard.searchAnchor, stripDirectionCard);
    }

    on_ScopeScreenNameChanged: stripDirectionCard._reloadPerScreenOverrides()

    function _reloadPerScreenOverrides(): void {
        if (stripDirectionCard._scopeScreenName === "" || !stripDirectionCard._overrides) {
            stripDirectionCard._perScreenOverrides = ({});
            stripDirectionCard._hasAxisOverrides = false;
        } else {
            stripDirectionCard._perScreenOverrides = stripDirectionCard._overrides.overrides(stripDirectionCard._scopeScreenName);
            stripDirectionCard._hasAxisOverrides = stripDirectionCard._overrides.hasOverrides(stripDirectionCard._scopeScreenName, "axis") === true;
        }
    }

    function _isModified(anchor: string): bool {
        void stripDirectionCard._rev;
        if (!stripDirectionCard.controller || !stripDirectionCard._values)
            return false;
        const meta = stripDirectionCard.controller.meta(anchor);
        if (!meta || meta.defaultValue === undefined)
            return false;
        return Math.round(Number(stripDirectionCard._values[anchor])) !== Math.round(Number(meta.defaultValue));
    }

    function _optionIndex(options: var, value: int): int {
        if (!options || options.length === 0)
            return 0;
        for (let i = 0; i < options.length; ++i) {
            if (Number(options[i].value) === value)
                return i;
        }
        return 0;
    }

    function _writeAxis(value: int): void {
        if (stripDirectionCard._scopeScreenName !== "" && stripDirectionCard._overrides)
            stripDirectionCard._overrides.setOverride(stripDirectionCard._scopeScreenName, "StripAxis", value);
        else if (stripDirectionCard._values)
            stripDirectionCard._values.stripAxis = value;
    }

    Connections {
        target: stripDirectionCard.controller

        function onChanged(): void {
            stripDirectionCard._rev = stripDirectionCard._rev + 1;
        }
    }

    Connections {
        target: stripDirectionCard._overrides

        function onChanged(): void {
            stripDirectionCard._reloadPerScreenOverrides();
        }
    }

    SettingGroup {
        width: parent.width

        SettingRow {
            id: stripAxisRow

            readonly property string searchAnchor: "stripAxis"

            objectName: "row_stripAxis"
            text: PlacementI18n.i18nc("row inside the Strip direction card", "Direction")
            modified: !stripDirectionCard._isPerScreen && stripDirectionCard._isModified("stripAxis")
            Accessible.description: PlacementI18n.i18nc("the words Match the screen shape, Side to side, and Top to bottom must match the option labels shown in the picker beside this text", "Which way the strip runs. Match the screen shape runs it top to bottom when the usable area is taller than it is wide, and side to side otherwise. Columns still divide across the strip whichever way it runs.")
            onReset: {
                if (stripDirectionCard.controller)
                    stripDirectionCard.controller.resetAnchors(["stripAxis"]);
            }

            Component.onCompleted: {
                if (stripDirectionCard.scroller)
                    stripDirectionCard.scroller.registerSearchAnchor(searchAnchor, stripAxisRow);
            }
            Component.onDestruction: {
                if (stripDirectionCard.scroller)
                    stripDirectionCard.scroller.unregisterSearchAnchor(searchAnchor, stripAxisRow);
            }

            Style.ComboBox {
                id: stripAxisCombo

                objectName: "stripAxisCombo"
                width: 240
                model: stripDirectionCard._stripAxisOptions.map(o => o.text)
                Accessible.name: PlacementI18n.i18n("Strip direction")
                onModelChanged: {
                    if (!popup.visible && count > 0)
                        currentIndex = stripDirectionCard._optionIndex(stripDirectionCard._stripAxisOptions, stripDirectionCard._effectiveStripAxis);
                }
                onActivated: idx => {
                    if (idx >= 0 && idx < stripDirectionCard._stripAxisOptions.length)
                        stripDirectionCard._writeAxis(Number(stripDirectionCard._stripAxisOptions[idx].value));
                }

                Binding {
                    target: stripAxisCombo
                    property: "currentIndex"
                    value: stripDirectionCard._optionIndex(stripDirectionCard._stripAxisOptions, stripDirectionCard._effectiveStripAxis)
                    when: !stripAxisCombo.popup.visible
                    restoreMode: Binding.RestoreNone
                }

                Binding {
                    target: stripAxisCombo.popup
                    property: "width"
                    value: Math.max(stripAxisCombo.width, 280)
                    restoreMode: Binding.RestoreNone
                }

                Binding {
                    target: stripAxisCombo.popup
                    property: "x"
                    value: stripAxisCombo.width - stripAxisCombo.popup.width
                    restoreMode: Binding.RestoreNone
                }

                Binding {
                    target: stripAxisCombo.popup
                    property: "leftMargin"
                    value: Metrics.space8
                    restoreMode: Binding.RestoreNone
                }

                Binding {
                    target: stripAxisCombo.popup
                    property: "rightMargin"
                    value: Metrics.space8
                    restoreMode: Binding.RestoreNone
                }
            }
        }
    }
}
