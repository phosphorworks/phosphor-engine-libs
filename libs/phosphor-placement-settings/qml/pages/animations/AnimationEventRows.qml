// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.placementsettings

// The settings of one animation event: its curve, its duration, its shader pack and the parameters of the pack. A
// value that is the event's own shows the reset button, which gives the event the value of the events above it again.
Column {
    id: root

    required property AnimationEventState event
    // The names of the events of the page, by path.
    property var eventLabels: ({})

    readonly property Item _overlay: T.Overlay.overlay
    readonly property bool _spring: root.event.currentTimingMode === CurvePresets.timingModeSpring
    readonly property bool _followsPack: !root.event._ownsShaderPack && !root.event._shaderBlocksInherited
    readonly property string _inheritedFrom: root.eventLabels[root.event._inheritedShaderParams.path || ""] || root.event._inheritedShaderParams.label || ""

    readonly property var _packs: {
        void (root.event._shaderRegistryRev);
        const packs = root.event.shaders.availableShaderEffectsForPath(root.event.eventPath).map(pack => ({
                    "id": String(pack.id),
                    "name": String(pack.name || pack.id)
                }));
        packs.sort((left, right) => left.name.localeCompare(right.name));
        const current = root.event.currentShaderEffectId;
        if (current !== "" && !packs.some(pack => pack.id === current))
            packs.push({
                "id": current,
                "name": PlacementI18n.i18nc("@info item missing", "(missing: %1)", current)
            });
        return [
            {
                "id": "",
                "name": PlacementI18n.i18nc("@item:inlistbox no shader pack", "None")
            }
        ].concat(packs);
    }
    readonly property int _packIndex: Math.max(0, root._packs.findIndex(pack => pack.id === root.event.currentShaderEffectId))

    readonly property var _packParameters: {
        void (root.event._shaderRegistryRev);
        const id = root.event.currentShaderEffectId;
        return id === "" ? [] : root.event.shaders.shaderParametersForPath(id, root.event.eventPath);
    }

    // The values that the event plays. Its map replaces the whole map above, so a parameter that the map does not have
    // has the default of the pack, and not the value above.
    readonly property var _values: {
        const values = root.event.currentShaderParams;
        if (!root._followsPack || root.event.currentShaderPresetId !== "" || !root.event._ownsShaderParamsOnly)
            return values;
        const defaults = {};
        for (const parameter of root._packParameters) {
            if (parameter.default !== undefined)
                defaults[parameter.id] = parameter.default;
        }
        return Object.assign(defaults, values);
    }

    // An event that follows the pack of the events above it also goes back to their values, not to those of the pack.
    readonly property var _parameters: {
        const parameters = root._packParameters;
        if (!root._followsPack || root.event.currentShaderPresetId !== "")
            return parameters;
        const above = root.event._aboveShaderParams;
        return parameters.map(parameter => above[parameter.id] === undefined ? parameter : Object.assign({}, parameter, {
                "default": above[parameter.id]
            }));
    }

    // The parameters of an event that follows the pack, after a reset. Without a locked value of its own, the event
    // stores none. With one, it also stores the values above, because its map replaces the whole map above.
    function _lockedOverAbove(): var {
        const above = root.event._aboveShaderParams;
        const stored = root.event._primaryRawShader.parameters || {};
        const own = {};
        for (const id of Object.keys(parameters.lockedParams || {})) {
            const value = parameters._effectiveValues[id];
            if (parameters.lockedParams[id] !== true || value === undefined)
                continue;
            if (above[id] === undefined ? stored[id] !== undefined : value !== above[id])
                own[id] = value;
        }
        return Object.keys(own).length === 0 ? {} : Object.assign({}, above, own);
    }

    function _nameOf(text: string): string {
        return PlacementI18n.i18nc("@label %1 is a setting, %2 is an animation event", "%1, %2", text, root.event.eventLabel);
    }

    width: parent ? parent.width : implicitWidth

    component ValueText: Text {
        textFormat: Text.PlainText
        color: Theme.text
        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textBody
        font.weight: Metrics.weightBody
    }

    component Choice: Style.ComboBox {
        id: choice

        property int shown: 0
        property real listWidth: choice.width

        // The list keeps its choice while it is open.
        Binding {
            target: choice
            property: "currentIndex"
            value: choice.shown
            when: !choice.popup.visible
            restoreMode: Binding.RestoreNone
        }

        Binding {
            target: choice.popup
            property: "width"
            value: choice.listWidth
            restoreMode: Binding.RestoreNone
        }

        Binding {
            target: choice.popup
            property: "x"
            value: choice.width - choice.popup.width
            restoreMode: Binding.RestoreNone
        }

        onModelChanged: {
            if (!choice.popup.visible && choice.count > 0)
                choice.currentIndex = choice.shown;
        }
    }

    SettingRow {
        objectName: "eventCurveTypeRow"
        text: PlacementI18n.i18nc("@label:listbox easing or spring", "Curve type")
        accessibleName: root._nameOf(text)

        Choice {
            objectName: "eventCurveType"
            width: 150
            model: [PlacementI18n.i18n("Easing"), PlacementI18n.i18n("Spring")]
            shown: root.event.currentTimingMode
            Accessible.name: root._nameOf(PlacementI18n.i18nc("@label:listbox easing or spring", "Curve type"))
            onActivated: index => {
                if (index === root.event.currentTimingMode)
                    return;
                root.event.currentTimingMode = index;
                root.event.commitCurveOverride();
            }
        }
    }

    SettingRow {
        objectName: "eventCurveRow"
        text: PlacementI18n.i18nc("@label the curve of an animation", "Curve")
        accessibleName: root._nameOf(text)
        // The name of the curve and the minimum distance are only in the settings file. They have no row, so this reset
        // removes them too.
        modified: ["curve", "presetName", "minDistance"].some(field => root.event._primaryRaw[field] !== undefined)
        onReset: root.event._clearFieldsOnAll(["curve", "presetName", "minDistance"])

        Row {
            spacing: Metrics.space12

            CurvePicture {
                anchors.verticalCenter: parent.verticalCenter
                curve: root.event.currentCurveString
                Accessible.ignored: true
            }

            ValueText {
                objectName: "eventCurveName"
                anchors.verticalCenter: parent.verticalCenter
                text: Curves.label(root.event.currentCurveString)
            }

            PushButton {
                id: customize

                objectName: "eventCustomizeCurve"
                anchors.verticalCenter: parent.verticalCenter
                text: PlacementI18n.i18n("Customize…")
                Accessible.name: PlacementI18n.i18nc("@action:button %1 is an animation event", "Customize the curve, %1", root.event.eventLabel)
                onClicked: {
                    curveDialog.active = true;
                    (curveDialog.item as CurveEditorDialog).open();
                }
            }
        }
    }

    // A spring has no duration. The row then shows only for an event with a duration of its own, for its reset button.
    SettingRow {
        objectName: "eventDurationRow"
        visible: !root._spring || root.event._ownsDurationOverride
        text: PlacementI18n.i18n("Duration")
        accessibleName: root._nameOf(text)
        modified: root.event._ownsDurationOverride
        onReset: root.event._clearFieldOnAll("duration")

        Style.Slider {
            id: duration

            objectName: "eventDuration"
            enabled: !root._spring
            from: root.event.shaders.durationMin
            to: root.event.shaders.durationMax
            stepSize: 10
            suffix: PlacementI18n.i18nc("milliseconds, unit appended to a slider value", "ms")
            Accessible.name: root._nameOf(PlacementI18n.i18n("Duration"))
            onMoved: {
                root.event.currentDuration = Math.round(value);
                root.event.commitDurationOverride();
            }

            Binding {
                target: duration
                property: "value"
                value: root.event.currentDuration
                when: !duration.pressed
                restoreMode: Binding.RestoreNone
            }
        }
    }

    // An animation set can give an event these two values. The rows show only then, for their reset buttons. The General
    // page has the controls.
    SettingRow {
        objectName: "eventSequenceRow"
        visible: root.event._primaryRaw.sequenceMode !== undefined
        text: PlacementI18n.i18n("Multiple windows")
        accessibleName: root._nameOf(text)
        modified: visible
        onReset: root.event._clearFieldsOnAll(["sequenceMode"])

        ValueText {
            text: root.event._primaryRaw.sequenceMode === 1 ? PlacementI18n.i18n("One by one") : PlacementI18n.i18n("All at once")
        }
    }

    SettingRow {
        objectName: "eventStaggerRow"
        visible: root.event._primaryRaw.staggerInterval !== undefined
        text: PlacementI18n.i18n("Stagger delay")
        accessibleName: root._nameOf(text)
        modified: visible
        onReset: root.event._clearFieldsOnAll(["staggerInterval"])

        ValueText {
            text: PlacementI18n.i18n("%1 ms", root.event._primaryRaw.staggerInterval ?? 0)
        }
    }

    SettingRow {
        objectName: "eventPackRow"
        visible: root.event._shaderLegSupported
        text: PlacementI18n.i18nc("@label:listbox", "Shader pack")
        accessibleName: root._nameOf(text)
        modified: !root._followsPack || root.event._primaryRawShader.presetId !== undefined || (root.event._storesShaderOverride && root._packParameters.length === 0)
        onReset: root.event._clearShaderOverrideOnAll()

        Choice {
            objectName: "eventPack"
            width: 150
            model: root._packs.map(pack => pack.name)
            shown: root._packIndex
            listWidth: 240
            Accessible.name: root._nameOf(PlacementI18n.i18nc("@label:listbox", "Shader pack"))
            // The pack that shows already is often that of the events above. To pick it again changes nothing.
            onActivated: index => {
                if (index !== root._packIndex)
                    root.event.pickShader(root._packs[index].id);
            }
        }
    }

    PackEditorBody {
        id: parameters

        width: parent.width
        visible: root.event._shaderLegSupported && root.event.currentShaderEffectId !== ""
        packId: visible ? root.event.currentShaderEffectId : ""
        packDisplayName: root._packs[root._packIndex]?.name ?? ""
        parameters: root._parameters
        currentValues: root._values
        asRows: true
        subject: root.event.eventLabel
        presetBridge: root.event.presets
        presetId: root.event.currentShaderPresetId
        ownValues: root.event._primaryRawShader.parameters || ({})
        inheritedValues: root.event._inheritedShaderParams.parameters || ({})
        inheritedFrom: root._inheritedFrom
        onValueChanged: (effectId, paramId, value) => root.event._writeShaderParam(effectId, paramId, value)
        onRandomizeRequested: rolled => root.event._writeAllShaderParams(root.event.currentShaderEffectId, rolled)
        onResetRequested: defaults => {
            if (root._followsPack)
                root.event._setShaderParamsOnAll(root._lockedOverAbove());
            else
                root.event.resetShaderParams(defaults);
        }
        onPresetSelected: id => root.event._setShaderPresetOnAll(id)
        onPresetDeleted: id => root.event.dropDeletedPreset(id)
        onPresetRevertRequested: root.event._setShaderParamsOnAll({})
        onInheritedRevertRequested: root.event.revertInheritedShaderParams()
    }

    // Another pack has other parameters, so the locks go. The editor sets the locks itself, so this is no binding.
    Connections {
        target: root.event

        function onLockedShaderParamsChanged() {
            parameters.lockedParams = root.event.lockedShaderParams;
        }
    }

    // The dialog of a row that the user never opens costs nothing.
    Loader {
        id: curveDialog

        active: false
        visible: false
        sourceComponent: CurveEditorDialog {
            objectName: "curveDialog"
            overlayParent: root._overlay ?? root
            hostItem: root
            focusReturnItem: customize
            fallbackFocusItem: customize
            animations: root.event.shaders
            unset: !root.event._ownsCurveOverride
            eventLabel: root.event.eventLabel
            timingMode: root.event.currentTimingMode
            easingCurve: root.event.currentEasingCurve
            springOmega: root.event.currentSpringOmega
            springZeta: root.event.currentSpringZeta
            duration: root.event.currentDuration
            onCurveApplied: curve => {
                root.event.currentEasingCurve = curve;
                root.event.currentTimingMode = CurvePresets.timingModeEasing;
                root.event.commitCurveOverride();
            }
            onSpringApplied: (omega, zeta) => {
                root.event.currentSpringOmega = omega;
                root.event.currentSpringZeta = zeta;
                root.event.currentTimingMode = CurvePresets.timingModeSpring;
                root.event.commitCurveOverride();
            }
        }
    }
}
