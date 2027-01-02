// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief Timing + shader editor body for the per-event animation card and
 *        GlobalTimingDefaultsCard.
 *
 * Owns the working-state properties for both axes (curve / duration for timing,
 * effect id / parameter map for shader) and renders the widget tree the
 * per-event card needs (CurveThumbnail + Customize button -> CurveEditorDialog,
 * timing-mode combo, duration slider, shader picker + PackEditorBody).
 *
 * The links that revert an override are plain text. The line under the text is
 * their sign of keyboard focus so the row width never shifts on focus.
 */
Column {
    id: root

    /// Plain-text inline revert link that signals keyboard focus with an
    /// underline without changing font weight or width.
    component InlineRevertLink: T.AbstractButton {
        id: link

        padding: 0
        hoverEnabled: true
        activeFocusOnTab: true
        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textLabel
        font.weight: Metrics.weightBody
        font.bold: false
        font.underline: link.activeFocus
        implicitWidth: label.implicitWidth
        implicitHeight: Math.max(Metrics.lineLabel, label.implicitHeight)
        Accessible.role: Accessible.Button
        Accessible.name: link.text

        Keys.onReturnPressed: event => {
            event.accepted = true;
            if (!event.isAutoRepeat)
                link.clicked();
        }
        Keys.onEnterPressed: event => {
            event.accepted = true;
            if (!event.isAutoRepeat)
                link.clicked();
        }

        contentItem: Text {
            id: label

            text: link.text
            textFormat: Text.PlainText
            font: link.font
            color: link.activeFocus || link.hovered ? Theme.accent : Theme.muted
            verticalAlignment: Text.AlignVCenter
        }

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.NoButton
            cursorShape: Qt.PointingHandCursor
        }
    }

    /// The animations controller (AnimationsPageController): the duration
    /// bounds, and the curve dialog's spring bounds and preset save.
    required property QtObject animations

    readonly property Item _overlay: T.Overlay.overlay

    // Collapse outright when every child is hidden.
    visible: root.showTimingSection || root.shaderLegSupported

    // ── Working state: full read-write surface ──────────────────────
    property int timingMode: CurvePresets.timingModeEasing
    property int duration: CurvePresets.defaultDurationMs
    property string easingCurve: CurvePresets.defaultEasingCurve
    property real springOmega: CurvePresets.defaultSpringOmega
    property real springZeta: CurvePresets.defaultSpringZeta
    property string shaderEffectId: ""
    property var shaderParams: ({})
    property alias lockedShaderParams: paramEditorBody.lockedParams

    // ── Configuration inputs ────────────────────────────────────────
    property string eventLabel: ""
    property bool shaderLegSupported: true
    property bool showTimingSection: true
    property bool simpleTiming: false
    property bool showOverrideStatus: false
    property bool curveOverridden: false
    /// The curve that shows is not the value of the setting: an inherited curve, or a default in
    /// place of a text that is no curve. Apply in the curve dialog then always sends the curve.
    property bool curveUnset: root.showOverrideStatus && !root.curveOverridden
    property bool durationOverridden: false
    property bool shaderOwnsPack: false
    property bool shaderOwnsParamsOnly: false
    property bool shaderOwnsPresetOnly: false
    property bool shaderOwnsPreset: shaderOwnsPresetOnly
    property bool shaderOverrideStored: false
    property bool shaderBlocksInherited: false
    property bool shaderParamsStale: false
    property bool shaderPackRemovable: shaderOwnsPack
    property bool shaderPackNameIsExact: shaderOwnsPack
    property var availableShaders: []
    property var shaderParamSchema: []

    // ── Shader-param editor feature toggles ─────────────────────────
    property bool enableLocking: false
    property bool enableRandomize: false
    property bool enableReset: enableRandomize
    property bool enableImage: false
    property bool shaderSectionExpanded: false
    property bool previewActive: true
    property QtObject shaderPreviewController: null
    required property QtObject shaderPresetBridge
    property bool shaderSupportsPresets: true
    property string shaderPresetId: ""
    required property var shaderOwnParams
    property var shaderInheritedParams: ({})
    property string shaderInheritedFrom: ""

    // ── Computed ────────────────────────────────────────────────────
    readonly property bool shaderSectionExpandable: shaderEffectId.length > 0 && (shaderDescription.length > 0 || (shaderParamSchema || []).length > 0 || shaderPreviewController !== null)

    readonly property var _shaderEffect: {
        if (shaderEffectId.length === 0)
            return null;
        const list = availableShaders || [];
        for (let i = 0; i < list.length; ++i) {
            const e = list[i];
            if (e && e.id === shaderEffectId)
                return e;
        }
        return null;
    }

    readonly property string shaderName: {
        if (shaderEffectId.length === 0)
            return "";
        if (_shaderEffect && _shaderEffect.name)
            return _shaderEffect.name;
        return PlacementI18n.i18nc("@info item missing", "(missing: %1)", shaderEffectId);
    }

    readonly property string shaderDescription: (_shaderEffect && typeof _shaderEffect.description === "string") ? _shaderEffect.description : ""
    readonly property bool _anyPackAvailable: Boolean(availableShaders && availableShaders.length > 0)

    readonly property var _shaderOptions: {
        const out = [
            {
                "id": "",
                "label": PlacementI18n.i18nc("@item:inlistbox no shader pack", "None")
            }
        ];
        const sorted = (root.availableShaders || []).slice().filter(e => e && e.id);
        sorted.sort((a, b) => {
            const catA = String(a.category || "");
            const catB = String(b.category || "");
            if (catA !== catB)
                return catA.localeCompare(catB);
            const nameA = String(a.name || a.id || "");
            const nameB = String(b.name || b.id || "");
            return nameA.localeCompare(nameB);
        });
        let foundCurrent = root.shaderEffectId.length === 0;
        for (let i = 0; i < sorted.length; ++i) {
            const eff = sorted[i];
            const cat = String(eff.category || "");
            const name = String(eff.name || eff.id);
            const id = String(eff.id);
            if (id === root.shaderEffectId)
                foundCurrent = true;
            out.push({
                "id": id,
                "label": cat.length > 0 ? (cat + " / " + name) : name
            });
        }
        if (!foundCurrent && root.shaderEffectId.length > 0) {
            out.push({
                "id": root.shaderEffectId,
                "label": PlacementI18n.i18nc("@info item missing", "(missing: %1)", root.shaderEffectId)
            });
        }
        return out;
    }

    function _shaderOptionIndex(): int {
        for (let i = 0; i < root._shaderOptions.length; ++i) {
            if (root._shaderOptions[i].id === root.shaderEffectId)
                return i;
        }
        return 0;
    }

    readonly property string _shaderOwnershipCaption: {
        if (shaderOwnsPack)
            return PlacementI18n.i18n("Overridden for this event");

        if (shaderOwnsParamsOnly) {
            if (shaderParamsStale)
                return PlacementI18n.i18n("Following the inherited pack, with saved settings that no longer apply");

            if (shaderOwnsPreset)
                return PlacementI18n.i18n("Following the inherited pack, with a preset and settings of its own");

            return PlacementI18n.i18n("Following the inherited pack, with settings of its own");
        }

        if (shaderOwnsPreset)
            return PlacementI18n.i18n("Following the inherited pack, with a preset of its own");

        return PlacementI18n.i18n("Following the inherited value");
    }

    readonly property string curveString: {
        if (timingMode === CurvePresets.timingModeSpring)
            return "spring:" + springOmega.toFixed(2) + "," + springZeta.toFixed(2);
        return easingCurve;
    }

    // ── Signals ─────────────────────────────────────────────────────
    signal valueChanged
    signal durationEdited
    signal curveEdited
    signal curveRevertRequested
    signal durationRevertRequested
    signal shaderRevertRequested
    signal shaderEffectActivated(string id)
    signal shaderParamWriteRequested(string effectId, string paramId, var value)
    signal shaderPresetWriteRequested(string presetId)
    signal shaderPresetDeleted(string presetId)
    signal shaderPresetRevertRequested
    signal shaderInheritedRevertRequested
    signal randomizeRequested(var rolled)
    signal resetRequested(var defaults)

    // ── Helpers ─────────────────────────────────────────────────────
    function summaryDescription(): string {
        if (timingMode === CurvePresets.timingModeSpring) {
            const si = CurvePresets.springPresetIndex(springOmega, springZeta);
            if (si >= 0)
                return PlacementI18n.i18n("Spring · %1", CurvePresets.springPresets[si].label);
            return PlacementI18n.i18n("Spring · Custom");
        }
        const idx = CurvePresets.findIndices(easingCurve);
        if (idx.styleIndex >= 0)
            return PlacementI18n.i18nc("easing style, then direction", "%1 · %2", CurvePresets.easingStyles[idx.styleIndex].label, CurvePresets.easingDirections[idx.dirIndex].label);
        return PlacementI18n.i18n("Easing · Custom");
    }

    function summarySecondary(): string {
        if (timingMode === CurvePresets.timingModeSpring)
            return PlacementI18n.i18n("ω=%1 · ζ=%2", springOmega.toFixed(1), springZeta.toFixed(2));
        return PlacementI18n.i18n("%1 ms", duration);
    }

    function _openCurveDialog(triggerItem: Item): void {
        curveDialog.focusReturnItem = triggerItem;
        curveDialog.open();
    }

    width: parent ? parent.width : 0
    spacing: 0

    // ── Timing section ──────────────────────────────────────────────
    Column {
        width: parent.width
        visible: root.showTimingSection
        spacing: 0

        // Curve summary row: thumbnail + description + Customize…
        Item {
            width: parent.width
            visible: !root.simpleTiming
            implicitHeight: Math.max(curveThumb.implicitHeight, summaryCol.implicitHeight, customizeButton.implicitHeight) + Metrics.space16

            CurveThumbnail {
                id: curveThumb

                objectName: "profileCurveThumbnail"
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                implicitWidth: 96
                implicitHeight: 60
                curve: root.easingCurve
                timingMode: root.timingMode
                omega: root.springOmega
                zeta: root.springZeta
                onClicked: root._openCurveDialog(curveThumb)
            }

            PushButton {
                id: customizeButton

                objectName: "customizeCurveButton"
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                icon.name: "tune"
                text: PlacementI18n.i18n("Customize…")
                Accessible.name: root.eventLabel.length > 0 ? PlacementI18n.i18n("Customize curve for %1", root.eventLabel) : PlacementI18n.i18n("Customize curve")
                onClicked: root._openCurveDialog(customizeButton)
            }

            Column {
                id: summaryCol

                anchors.left: curveThumb.right
                anchors.leftMargin: Metrics.space12
                anchors.right: customizeButton.left
                anchors.rightMargin: Metrics.space12
                anchors.verticalCenter: parent.verticalCenter
                spacing: Metrics.space2

                Text {
                    width: parent.width
                    text: root.summaryDescription()
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: Theme.text
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textBody
                    font.weight: Metrics.weightStrong
                }

                Text {
                    width: parent.width
                    text: root.summarySecondary()
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: Theme.muted
                    font.family: Metrics.fontMono
                    font.pixelSize: Metrics.textLabel
                    font.weight: Metrics.weightBody
                }

                Item {
                    width: parent.width
                    visible: root.showOverrideStatus
                    implicitHeight: Math.max(curveStatusText.implicitHeight, curveRevertLink.implicitHeight)

                    Text {
                        id: curveStatusText

                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter
                        width: curveRevertLink.visible ? Math.min(implicitWidth, Math.max(0, parent.width - curveRevertLink.implicitWidth - Metrics.space8)) : parent.width
                        text: root.curveOverridden ? PlacementI18n.i18n("Overridden for this event") : PlacementI18n.i18n("Following the inherited value")
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: Theme.muted
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textLabel
                        font.weight: Metrics.weightBody
                    }

                    InlineRevertLink {
                        id: curveRevertLink

                        objectName: "curveRevertLink"
                        x: curveStatusText.width > 0 ? (curveStatusText.width + Metrics.space8) : 0
                        anchors.verticalCenter: parent.verticalCenter
                        visible: root.curveOverridden
                        text: PlacementI18n.i18n("Revert curve to inherited")
                        onClicked: root.curveRevertRequested()
                    }
                }
            }
        }

        // Timing mode: Easing vs Spring discriminator.
        SettingRow {
            width: parent.width
            visible: !root.simpleTiming
            text: PlacementI18n.i18n("Timing mode")

            Style.ComboBox {
                id: timingModeCombo

                objectName: "timingModeCombo"
                width: 160
                Accessible.name: PlacementI18n.i18n("Timing mode")
                model: [PlacementI18n.i18n("Easing"), PlacementI18n.i18n("Spring")]
                onModelChanged: {
                    if (!popup.visible && count > 0)
                        currentIndex = root.timingMode;
                }
                onActivated: index => {
                    root.timingMode = index;
                    root.curveEdited();
                    root.valueChanged();
                }

                Binding {
                    target: timingModeCombo
                    property: "currentIndex"
                    value: root.timingMode
                    when: !timingModeCombo.popup.visible
                    restoreMode: Binding.RestoreNone
                }

                Binding {
                    target: timingModeCombo.popup
                    property: "leftMargin"
                    value: Metrics.space8
                    restoreMode: Binding.RestoreNone
                }

                Binding {
                    target: timingModeCombo.popup
                    property: "rightMargin"
                    value: Metrics.space8
                    restoreMode: Binding.RestoreNone
                }
            }
        }

        // Spring stand-in for the hidden Duration row.
        Item {
            width: parent.width
            visible: root.timingMode === CurvePresets.timingModeSpring
            implicitHeight: springHintText.implicitHeight + Metrics.space16

            Rectangle {
                width: parent.width
                height: Metrics.lineWidth
                color: Theme.line
                visible: !root.simpleTiming
            }

            Text {
                id: springHintText

                objectName: "springDurationHint"
                y: Metrics.space8
                width: parent.width
                text: root.simpleTiming ? PlacementI18n.i18n("A spring curve is set, so the duration has no effect. Change the curve in Global animation defaults, or switch to Advanced in the sidebar to change it for this event.") : PlacementI18n.i18n("A spring curve derives its own settle time from its parameters, so there is no duration to set. Switch the timing mode to Easing to use a duration.")
                textFormat: Text.PlainText
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textLabel
                font.weight: Metrics.weightBody
                font.italic: true
                color: Theme.muted
                wrapMode: Text.WordWrap
            }
        }

        Column {
            width: parent.width
            visible: root.timingMode === CurvePresets.timingModeEasing
            spacing: 0

            Rectangle {
                width: parent.width
                height: Metrics.lineWidth
                color: Theme.line
                visible: !root.simpleTiming
            }

            Item {
                width: parent.width
                implicitHeight: durationRow.implicitHeight

                SettingRow {
                    id: durationRow

                    width: parent.width
                    text: PlacementI18n.i18n("Duration")

                    Style.Slider {
                        id: durationSlider

                        objectName: "durationSlider"
                        from: root.animations.durationMin
                        to: root.animations.durationMax
                        stepSize: 10
                        suffix: PlacementI18n.i18nc("milliseconds, unit appended to a slider value", "ms")
                        Accessible.name: PlacementI18n.i18n("Animation duration")
                        onMoved: {
                            root.duration = Math.round(value);
                            root.durationEdited();
                            root.valueChanged();
                        }

                        Binding {
                            target: durationSlider
                            property: "value"
                            value: root.duration
                            when: !durationSlider.pressed
                            restoreMode: Binding.RestoreNone
                        }
                    }
                }
            }
        }

        // Duration status caption & revert link.
        Item {
            width: parent.width
            visible: root.showOverrideStatus && (root.timingMode === CurvePresets.timingModeEasing || root.durationOverridden)
            implicitHeight: Math.max(durationStatusText.implicitHeight, durationRevertLink.implicitHeight) + Metrics.space8

            Text {
                id: durationStatusText

                anchors.left: parent.left
                anchors.top: parent.top
                visible: root.timingMode === CurvePresets.timingModeEasing
                width: durationRevertLink.visible ? Math.min(implicitWidth, Math.max(0, parent.width - durationRevertLink.implicitWidth - Metrics.space8)) : parent.width
                text: root.durationOverridden ? PlacementI18n.i18n("Overridden for this event") : PlacementI18n.i18n("Following the inherited value")
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.muted
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textLabel
                font.weight: Metrics.weightBody
            }

            InlineRevertLink {
                id: durationRevertLink

                objectName: "durationRevertLink"
                x: durationStatusText.visible && durationStatusText.width > 0 ? (durationStatusText.width + Metrics.space8) : 0
                anchors.top: parent.top
                visible: root.durationOverridden
                text: PlacementI18n.i18n("Revert duration to inherited")
                onClicked: root.durationRevertRequested()
            }
        }
    }

    // ── Shader section ──────────────────────────────────────────────
    Rectangle {
        width: parent.width
        height: Metrics.lineWidth
        color: Theme.line
        visible: root.shaderLegSupported && root.showTimingSection
    }

    // Empty state when no shader pack resolves.
    Item {
        width: parent.width
        visible: root.shaderLegSupported && root.shaderEffectId.length === 0
        implicitHeight: Math.max(emptyShaderText.implicitHeight, emptyShaderRevertLink.implicitHeight) + Metrics.space16

        Text {
            id: emptyShaderText

            anchors.left: parent.left
            anchors.right: emptyShaderRevertLink.visible ? emptyShaderRevertLink.left : parent.right
            anchors.rightMargin: emptyShaderRevertLink.visible ? Metrics.space8 : 0
            anchors.verticalCenter: parent.verticalCenter
            text: {
                if (root.shaderBlocksInherited)
                    return PlacementI18n.i18n("No shader for this event, and no inherited one either.");
                return root._anyPackAvailable ? PlacementI18n.i18n("No shader pack. Set one below.") : PlacementI18n.i18n("No shader pack.");
            }
            textFormat: Text.PlainText
            wrapMode: Text.WordWrap
            color: Theme.muted
            font.family: Metrics.fontUi
            font.pixelSize: Metrics.textLabel
            font.weight: Metrics.weightBody
        }

        InlineRevertLink {
            id: emptyShaderRevertLink

            objectName: "emptyShaderRevertLink"
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            visible: root.showOverrideStatus && root.shaderOverrideStored
            text: PlacementI18n.i18n("Revert shader to inherited")
            onClicked: root.shaderRevertRequested()
        }
    }

    // Selected-shader header row (expandable).
    Item {
        id: selectedShaderRow

        width: parent.width
        visible: root.shaderLegSupported && root.shaderEffectId.length > 0
        implicitHeight: Math.max(Metrics.rowHeight, shaderMetaCol.implicitHeight + Metrics.space16)

        T.AbstractButton {
            id: shaderHeaderButton

            objectName: "shaderHeaderButton"
            anchors.fill: parent
            hoverEnabled: true
            enabled: root.shaderSectionExpandable
            Accessible.role: Accessible.Button
            Accessible.name: root.shaderName
            Accessible.description: root.showOverrideStatus ? root._shaderOwnershipCaption : ""
            onClicked: {
                if (root.shaderSectionExpandable)
                    root.shaderSectionExpanded = !root.shaderSectionExpanded;
            }

            background: Rectangle {
                radius: Metrics.radiusInner
                color: shaderHeaderButton.enabled && shaderHeaderButton.hovered ? Theme.hover : "transparent"

                Behavior on color {
                    Tint {}
                }

                FocusRing {
                    target: shaderHeaderButton
                    around: Metrics.radiusInner
                }
            }
        }

        Column {
            id: shaderMetaCol

            anchors.left: parent.left
            anchors.right: shaderRowActions.left
            anchors.rightMargin: Metrics.space12
            anchors.verticalCenter: parent.verticalCenter
            spacing: Metrics.space2

            Text {
                width: parent.width
                text: root.shaderName
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.text
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textBody
                font.weight: Metrics.weightStrong
            }

            Text {
                width: parent.width
                visible: root.shaderDescription.length > 0 && !root.shaderSectionExpanded
                text: root.shaderDescription
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.muted
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textLabel
                font.weight: Metrics.weightBody
            }

            Text {
                width: parent.width
                visible: root.showOverrideStatus
                Accessible.ignored: true
                text: root._shaderOwnershipCaption
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.muted
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textLabel
                font.weight: Metrics.weightBody
            }
        }

        Row {
            id: shaderRowActions

            z: 1
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            spacing: Metrics.space8

            InlineRevertLink {
                id: activeShaderRevertLink

                objectName: "activeShaderRevertLink"
                anchors.verticalCenter: parent.verticalCenter
                visible: root.showOverrideStatus && root.shaderOverrideStored && !root.shaderPackRemovable
                text: PlacementI18n.i18n("Revert shader to inherited")
                onClicked: root.shaderRevertRequested()
            }

            TipIconButton {
                id: shaderRemoveButton

                readonly property string actionLabel: {
                    if (!root.shaderPackRemovable)
                        return PlacementI18n.i18n("Use no shader for this event");
                    if (!root.shaderPackNameIsExact)
                        return PlacementI18n.i18n("Remove the shader pack");
                    return PlacementI18n.i18n("Remove %1", root.shaderName);
                }

                objectName: "shaderRemoveButton"
                anchors.verticalCenter: parent.verticalCenter
                iconName: "trash"
                text: shaderRemoveButton.actionLabel
                onClicked: {
                    const shownBefore = root.shaderEffectId;
                    if (root.shaderPackRemovable)
                        root.shaderRevertRequested();
                    else
                        root.shaderEffectActivated("");
                    if (root.shaderEffectId !== shownBefore)
                        root.shaderSectionExpanded = false;
                }
            }

            Icon {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.shaderSectionExpandable
                name: "chevronRight"
                size: Metrics.iconSmall
                color: shaderHeaderButton.enabled && shaderHeaderButton.hovered ? Theme.text : Theme.muted
                rotation: root.shaderSectionExpanded ? 90 : 0

                Behavior on rotation {
                    SnapSpring {}
                }
            }
        }
    }

    // Clipped, animated expansion body (statically instantiated for lockedShaderParams alias).
    Item {
        id: shaderExpansionClip

        readonly property bool effectiveExpanded: root.shaderSectionExpanded && root.shaderSectionExpandable && root.shaderLegSupported

        width: parent.width
        height: effectiveExpanded ? shaderExpansionBody.implicitHeight : 0
        clip: true
        opacity: effectiveExpanded ? 1 : 0
        visible: height > 0 || opacity > 0
        enabled: effectiveExpanded

        Behavior on height {
            FlowSpring {}
        }

        Behavior on opacity {
            Fade {}
        }

        Column {
            id: shaderExpansionBody

            width: parent.width
            spacing: Metrics.space8
            bottomPadding: Metrics.space8

            Text {
                width: parent.width
                visible: root.shaderDescription.length > 0
                text: root.shaderDescription
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
                color: Theme.muted
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textLabel
                font.weight: Metrics.weightBody
            }

            PackEditorBody {
                id: paramEditorBody

                width: parent.width
                packId: root.shaderEffectId
                packDisplayName: root.shaderName
                parameters: root.shaderParamSchema
                currentValues: root.shaderParams
                enableLocking: root.enableLocking
                enableRandomize: root.enableRandomize
                enableReset: root.enableReset
                enableImage: root.enableImage
                previewKind: "animation"
                previewController: root.shaderPreviewController
                previewActive: root.previewActive && shaderExpansionClip.effectiveExpanded
                previewCurve: root.curveString
                previewDuration: root.duration
                presetBridge: root.shaderPresetBridge
                supportsPresets: root.shaderSupportsPresets
                presetId: root.shaderPresetId
                ownValues: root.shaderOwnParams
                inheritedValues: root.shaderInheritedParams
                inheritedFrom: root.shaderInheritedFrom
                onInheritedRevertRequested: root.shaderInheritedRevertRequested()
                onPresetSelected: id => root.shaderPresetWriteRequested(id)
                onPresetDeleted: id => root.shaderPresetDeleted(id)
                onPresetRevertRequested: root.shaderPresetRevertRequested()
                onValueChanged: (effectId, paramId, value) => root.shaderParamWriteRequested(effectId, paramId, value)
                onRandomizeRequested: rolled => {
                    root.shaderParams = rolled;
                    root.randomizeRequested(rolled);
                }
                onResetRequested: defaults => {
                    root.shaderParams = defaults;
                    root.resetRequested(defaults);
                }
            }
        }
    }

    // ── Setter row ──────────────────────────────────────────────────
    SettingRow {
        id: setShaderRow

        objectName: "setShaderRow"
        width: parent.width
        visible: root.shaderLegSupported
        text: PlacementI18n.i18n("Set shader pack")

        Style.ComboBox {
            id: shaderPickerCombo

            objectName: "shaderPickerCombo"
            width: Math.min(240, Math.max(140, Math.round(setShaderRow.width * 0.45)))
            model: root._shaderOptions.map(o => o.label)
            displayText: currentIndex <= 0 ? PlacementI18n.i18nc("@action:button", "Select a pack…") : currentText
            Accessible.name: PlacementI18n.i18n("Set shader pack")
            Accessible.description: PlacementI18n.i18n("Set the shader pack this event uses")
            onModelChanged: {
                if (!popup.visible && count > 0)
                    currentIndex = root._shaderOptionIndex();
            }
            onActivated: idx => {
                if (idx < 0 || idx >= root._shaderOptions.length)
                    return;
                const sid = root._shaderOptions[idx].id || "";
                root.shaderEffectActivated(sid);
                root.shaderSectionExpanded = root.shaderEffectId.length > 0;
            }

            Binding {
                target: shaderPickerCombo
                property: "currentIndex"
                value: root._shaderOptionIndex()
                when: !shaderPickerCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: shaderPickerCombo.popup
                property: "width"
                value: Math.max(shaderPickerCombo.width, 320)
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: shaderPickerCombo.popup
                property: "x"
                value: shaderPickerCombo.width - shaderPickerCombo.popup.width
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: shaderPickerCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: shaderPickerCombo.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }
        }
    }

    // ── Hosted dialogs ──────────────────────────────────────────────
    CurveEditorDialog {
        id: curveDialog

        overlayParent: root._overlay ?? root
        hostItem: root
        fallbackFocusItem: customizeButton
        animations: root.animations
        unset: root.curveUnset
        eventLabel: root.eventLabel
        timingMode: root.timingMode
        easingCurve: root.easingCurve
        springOmega: root.springOmega
        springZeta: root.springZeta
        duration: root.duration
        onCurveApplied: curve => {
            root.easingCurve = curve;
            root.timingMode = CurvePresets.timingModeEasing;
            root.curveEdited();
            root.valueChanged();
        }
        onSpringApplied: (omega, zeta) => {
            root.springOmega = omega;
            root.springZeta = zeta;
            root.timingMode = CurvePresets.timingModeSpring;
            root.curveEdited();
            root.valueChanged();
        }
    }
}
