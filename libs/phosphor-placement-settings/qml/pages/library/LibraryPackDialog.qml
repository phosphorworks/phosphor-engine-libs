// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Dialogs
import QtQuick.Effects
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings
import "../../js/FocusReason.js" as FocusReason

// One pack of the library: what it is, where the app uses it, its parameters and its preview.
// A change of a parameter is a test. The app keeps it only when the user saves it as a preset.
T.Popup {
    id: root

    required property Item host
    /// The page controller of the kind of the pack.
    required property var bridge
    required property QtObject presets
    /// Deletes a pack of the user, a PackRemoval.
    required property QtObject removal
    property QtObject pointerPresets: null

    property var effect: null
    readonly property string packId: root.effect ? String(root.effect.id || "") : ""

    // From the host: the overlay of the popup itself changes with its parent.
    readonly property Item _overlay: root.host.T.Overlay.overlay
    property Item _opener: null
    /// Gets the focus after the dialog closes when the opener is gone.
    property Item fallbackFocus: null
    // A user of the keyboard continues to see the place of the focus.
    property int _focusReason: Qt.OtherFocusReason
    readonly property bool _appActive: Qt.application.state === Qt.ApplicationActive

    // The decorations have packs of two kinds, each with its own controller. The overlays have no
    // previewKind.
    readonly property string _kind: {
        if (root.packId === "")
            return "";
        const own = typeof root.bridge.previewKindFor === "function" ? root.bridge.previewKindFor(root.packId) : "";
        return own || root.bridge.previewKind || "zone";
    }
    readonly property QtObject _previewController: {
        if (root.packId === "")
            return null;
        const own = typeof root.bridge.previewControllerFor === "function" ? root.bridge.previewControllerFor(root.packId) : null;
        return own || root.bridge.previewController;
    }
    readonly property QtObject _presetBridge: root._kind === "pointer" ? root.pointerPresets : root.presets
    readonly property var _packInfo: {
        // The files of the pack can change while the dialog is open.
        void root.effect;
        return root._kind !== "" && root._kind !== "zone" && root._previewController ? (root._previewController.packInfo(root.packId) || ({})) : ({});
    }
    readonly property bool _listens: root._kind !== "" && root._kind !== "pointer" && (root._kind !== "animation" || root._packInfo.audio === true)

    readonly property var _parameters: root.effect && root.effect.parameters ? root.effect.parameters : []
    property var _usages: []
    property var _values: ({})
    property var _locked: ({})
    // The pack that the values belong to. A new pack gets a new preview, or the preview would first
    // draw with the values of the pack before it.
    property string _loadedPack

    // The preset that the dialog started from, with all its values and the names that it has.
    property var _presetRows: []
    property string _presetId: ""
    property var _presetValues: ({})
    property var _presetNames: []

    readonly property var _changed: {
        const marks = {};
        if (root._presetId === "")
            return marks;
        for (const name in root._values) {
            if (root._presetValues[name] !== undefined && !root._same(root._values[name], root._presetValues[name]))
                marks[name] = true;
        }
        return marks;
    }

    /// Open the dialog for @p effect. @p opener gets the focus again after it closes.
    function show(effect: var, opener: Item): void {
        root._opener = opener;
        root._focusReason = FocusReason.handOn(opener);
        root.effect = effect;
        root.open();
    }

    /// The files of the open pack changed: read all of it again, with a new preview.
    function reload(effect: var): void {
        const preset = root._presetId;
        const before = root._presetValues;
        const values = root._values;
        const locked = root._locked;
        const definitions = {};
        for (const parameter of root._parameters)
            definitions[parameter.id] = JSON.stringify(parameter);
        root._loadedPack = "";
        root.effect = effect;
        root._reset();
        // The test of the user continues: another pack can be the reason of the signal.
        if (preset !== "" && root._presetRows.some(row => row.id === preset))
            root._usePreset(preset);
        const kept = Object.assign({}, root._values);
        for (const parameter of root._parameters) {
            // The old value can be outside the range of a parameter that changed, or of another type.
            if (definitions[parameter.id] !== JSON.stringify(parameter))
                continue;
            for (const name of [parameter.id, parameter.id + "_svgSize"]) {
                if (values[name] !== undefined && !root._same(values[name], before[name]))
                    kept[name] = values[name];
            }
        }
        root._values = kept;
        root._locked = locked;
        editor.syncEditors();
        if (root.opened)
            root._listen(root._appActive);
        // Another pack can have the place of the one that the question names.
        if (deleteQuestion.opened) {
            deleteQuestion.text = root.removal.question(root.bridge, root.effect);
            if (deleteQuestion.text === "") {
                deleteQuestion.close();
                FocusReason.give(card, Qt.OtherFocusReason);
            }
        }
    }

    /// Close the dialog. The popup takes the focus away before it tells that it hides, so the reason
    /// comes first.
    function dismiss(): void {
        const reason = FocusReason.handOn(card.Window.activeFocusItem);
        // The pack can go away while the question for the name of a preset is open.
        presetName.close();
        deleteQuestion.close();
        root._focusReason = reason;
        root.close();
    }

    function _same(a: var, b: var): bool {
        if (typeof a === "number" && typeof b === "number")
            return Math.abs(a - b) < 1e-9;
        return String(a) === String(b);
    }

    function _reset(): void {
        root._locked = ({});
        root._usages = root.packId !== "" ? (root.bridge.shaderEffectUsages(root.packId) || []) : [];
        root._loadPresets();
        root._usePreset("");
        root._loadedPack = root.packId;
    }

    function _loadPresets(): void {
        root._presetRows = root._presetBridge && root.packId !== "" ? root._presetBridge.presetsFor(root.packId) : [];
    }

    function _usePreset(id: string): void {
        const preset = id !== "" && root._presetBridge ? (root._presetBridge.presetParams(root.packId, id) || ({})) : ({});
        const values = {};
        for (const parameter of root._parameters) {
            const value = preset[parameter.id] !== undefined ? preset[parameter.id] : parameter.default;
            if (value !== undefined)
                values[parameter.id] = value;
            // The editor keeps the size of a vector image next to its path.
            const size = parameter.id + "_svgSize";
            if (preset[size] !== undefined)
                values[size] = preset[size];
        }
        editor.clearSpinFocus();
        root._presetId = id;
        root._presetNames = Object.keys(preset);
        root._presetValues = values;
        root._values = values;
        editor.syncEditors();
    }

    function _setValue(name: string, value: var): void {
        const values = Object.assign({}, root._values);
        values[name] = value;
        root._values = values;
    }

    // A preset holds the values that the preset before it held and those that the user changed.
    function _savePreset(name: string): void {
        const values = {};
        for (const key in root._values) {
            if (root._presetNames.indexOf(key) >= 0 || !root._same(root._values[key], root._presetValues[key]))
                values[key] = root._values[key];
        }
        const id = root._presetBridge.savePreset(root.packId, name, values);
        if (id === "")
            return;
        root._loadPresets();
        root._usePreset(id);
    }

    function _askDelete(): void {
        deleteQuestion.text = root.removal.question(root.bridge, root.effect);
        // The pack can be gone from its folder.
        if (deleteQuestion.text !== "")
            deleteQuestion.ask(card.Window.activeFocusItem ?? card);
    }

    function _delete(): void {
        // The card of the pack goes away with the pack, so the focus goes to the search.
        if (root.removal.remove(root.bridge, root.effect))
            root._opener = null;
        // After a failure, the page tells the reason in a toast, which would be behind this dialog.
        root.dismiss();
    }

    function _listen(on: bool): void {
        const controller = root._previewController;
        if (!controller || typeof controller.startAudioCapture !== "function")
            return;
        if (on && root._listens)
            controller.startAudioCapture();
        else
            controller.stopAudioCapture();
    }

    objectName: "libraryPackDialog"
    modal: true
    dim: true
    focus: true
    padding: 0
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
    parent: _overlay ?? host
    anchors.centerIn: parent
    width: Math.min(760, parent && parent.width > 0 ? Math.max(360, parent.width - 2 * Metrics.pageMargin) : 760)
    height: Math.min(card.implicitHeight, parent && parent.height > 0 ? Math.max(320, parent.height - 2 * Metrics.pageMargin) : card.implicitHeight)

    onPackIdChanged: {
        if (root.visible)
            root._reset();
    }
    onAboutToShow: root._reset()
    onOpened: {
        root._listen(root._appActive);
        FocusReason.give(card, root._focusReason);
        // A press outside closes the dialog with the pointer.
        root._focusReason = Qt.OtherFocusReason;
    }
    onClosed: {
        root._listen(false);
        // A scan of the packs makes all cards again. The old card can still exist, but it does not show.
        const target = root._opener?.visible && root._opener.enabled ? root._opener : root.fallbackFocus;
        root._opener = null;
        if (target && target.visible && target.enabled)
            FocusReason.give(target, root._focusReason);
    }
    on_AppActiveChanged: {
        if (root.opened)
            root._listen(root._appActive);
    }
    onVisibleChanged: PlacementWindow.holdHistoryInput(root.host, root, visible)
    Component.onDestruction: {
        // A popup that goes away while it is open does not emit closed().
        if (root.opened)
            root._listen(false);
        PlacementWindow.holdHistoryInput(root.host, root, false);
    }

    background: Item {}

    T.Overlay.modal: Rectangle {
        color: Theme.shade
    }

    Connections {
        target: root.visible ? root._presetBridge : null

        function onPresetsChanged(packId) {
            if (packId !== root.packId)
                return;
            root._loadPresets();
            if (root._presetId !== "" && !root._presetRows.some(row => row.id === root._presetId))
                root._usePreset("");
        }

        function onPresetWriteFailed(reason) {
            PlacementWindow.showToast(root.host, reason);
        }
    }

    contentItem: DialogCard {
        id: card

        width: root.width
        title: root.effect ? String(root.effect.name || root.effect.id || "") : ""
        // "Close" is the safe answer: Return and Escape take it, and it is the last button.
        defaultAnswer: "reject"
        rejectText: PlacementI18n.i18n("Close")
        acceptText: root.effect && root.effect.isUserEffect ? PlacementI18n.i18nc("@action:button", "Delete pack") : ""
        onAccepted: root._askDelete()
        onRejected: root.dismiss()

        tools: Row {
            visible: root._parameters.length > 0
            spacing: Metrics.space8

            Style.ComboBox {
                id: presetChoice

                readonly property int _current: 1 + root._presetRows.findIndex(row => row.id === root._presetId)

                objectName: "libraryPresetChoice"
                width: 150
                model: [PlacementI18n.i18nc("@item:inlistbox", "No preset")].concat(root._presetRows.map(row => row.name))
                Accessible.name: PlacementI18n.i18nc("@label:listbox", "Preset")
                onActivated: index => root._usePreset(index > 0 ? root._presetRows[index - 1].id : "")

                Binding {
                    target: presetChoice
                    property: "currentIndex"
                    value: presetChoice._current
                    when: !presetChoice.popup.visible
                    restoreMode: Binding.RestoreNone
                }
            }

            TipIconButton {
                id: savePreset

                objectName: "librarySavePreset"
                anchors.verticalCenter: parent.verticalCenter
                iconName: "plus"
                text: PlacementI18n.i18nc("@action:button", "Save as new preset")
                onClicked: presetName.ask(savePreset)
            }
        }

        Item {
            id: body

            readonly property bool _wide: width >= 300 + Metrics.space20 + 280
            readonly property real _room: root.parent && root.parent.height > 0 ? root.parent.height - 2 * Metrics.pageMargin - 160 : 440

            width: parent.width
            implicitHeight: _wide ? Math.max(info.height, side.height) : side.height + Metrics.space12 + info.height

            // A pack can have many parameters, so this column scrolls.
            Style.ScrollView {
                id: info

                y: body._wide ? 0 : side.height + Metrics.space12
                width: body._wide ? body.width - side.width - Metrics.space20 : body.width
                height: Math.min(column.implicitHeight, Math.max(140, Math.min(480, body._room - (body._wide ? 0 : side.height + Metrics.space12))))
                contentWidth: availableWidth
                clip: true

                Column {
                    id: column

                    width: info.availableWidth
                    spacing: Metrics.space12

                    Row {
                        // Not the `visible` of a chip: that is false while this row hides, so no chip would show.
                        visible: categoryChip.text !== "" || root._usages.length > 0
                        spacing: Metrics.space8

                        Chip {
                            id: categoryChip

                            objectName: "libraryPackCategory"
                            visible: text !== ""
                            text: root.effect ? String(root.effect.category || "") : ""
                        }

                        Chip {
                            id: useChip

                            objectName: "libraryPackInUse"
                            visible: root._usages.length > 0
                            text: PlacementI18n.i18nc("@info the app uses this pack", "In use")
                            iconName: "check"
                            tone: "accent"
                        }
                    }

                    Text {
                        width: parent.width
                        visible: text !== ""
                        wrapMode: Text.WordWrap
                        text: root.effect ? String(root.effect.description || "") : ""
                        textFormat: Text.PlainText
                        color: Theme.text
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textBody
                        font.weight: Metrics.weightBody
                        lineHeight: Metrics.lineBody
                        lineHeightMode: Text.FixedHeight
                    }

                    Text {
                        objectName: "libraryPackSource"
                        width: parent.width
                        visible: text !== ""
                        wrapMode: Text.WordWrap
                        text: {
                            const author = root.effect ? String(root.effect.author || "") : "";
                            const version = root.effect ? String(root.effect.version || "") : "";
                            const parts = [];
                            if (author !== "" && version !== "")
                                parts.push(PlacementI18n.i18nc("@info the author and the version of a pack", "%1, version %2.", author, version));
                            else if (author !== "")
                                parts.push(PlacementI18n.i18nc("@info the author of a pack", "%1.", author));
                            else if (version !== "")
                                parts.push(PlacementI18n.i18nc("@info the version of a pack", "Version %1.", version));
                            if (root._usages.length > 0)
                                parts.push(PlacementI18n.i18nc("@info %1 is a list of places", "Used by %1.", root._usages.map(use => use.label || use.path).join(", ")));
                            return parts.join(" ");
                        }
                        textFormat: Text.PlainText
                        color: Theme.muted
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textLabel
                        font.weight: Metrics.weightBody
                    }

                    SettingGroup {
                        width: parent.width
                        visible: root._parameters.length > 0

                        PlacementShaderParamsEditor {
                            id: editor

                            objectName: "libraryPackParameters"
                            width: parent.width
                            reservesReset: true
                            trackWidth: 130
                            effectId: root.packId
                            enableImage: true
                            parameters: root._parameters
                            currentValues: root._values
                            hasPreset: root._presetId !== ""
                            supportsSingleParamClear: true
                            resetValues: root._presetValues
                            overriddenParams: root._changed
                            onValueChanged: (pack, name, value) => root._setValue(name, value)
                            onParamResetRequested: (pack, name) => {
                                if (root._presetValues[name] !== undefined)
                                    root._setValue(name, root._presetValues[name]);
                            }
                            onLockToggled: root._locked = editor.lockedParams
                            onLockAllRequested: root._locked = editor.lockedParams
                            onRandomizeRequested: values => root._values = values
                            onResetRequested: values => root._values = values
                            onRequestImagePicker: name => {
                                imageDialog.parameter = name;
                                imageDialog.open();
                            }

                            Binding {
                                target: editor
                                property: "lockedParams"
                                value: root._locked
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            Column {
                id: side

                x: body._wide ? body.width - width : Math.round((body.width - width) / 2)
                width: 300
                spacing: Metrics.space12

                PreviewFrame {
                    id: frame

                    readonly property bool _failed: preview.item !== null && preview.item.hasError === true

                    objectName: "libraryPackPreview"
                    width: parent.width
                    height: 170
                    status: _failed ? "error" : "ready"
                    text: _failed ? PlacementI18n.i18nc("@info shader preview", "The shader of this pack did not compile") : ""

                    Item {
                        anchors.fill: parent
                        // The frame cuts its content to a rectangle, so the picture would cover the round
                        // corners. The software renderer has no effects, so it gets no mask.
                        layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
                        layer.effect: MultiEffect {
                            maskEnabled: true
                            maskSource: corners
                            maskThresholdMin: 0.5
                            maskSpreadAtMin: 1
                        }

                        Loader {
                            id: preview

                            anchors.fill: parent
                            active: root.visible && root.packId !== "" && root.packId === root._loadedPack && root._previewController !== null
                            sourceComponent: root._kind === "zone" ? zonePreview : packPreview
                        }
                    }

                    Rectangle {
                        id: corners

                        anchors.fill: parent
                        visible: false
                        layer.enabled: true
                        layer.smooth: true
                        radius: frame.radius
                        color: "black"
                    }
                }

                Text {
                    width: parent.width
                    visible: text !== ""
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: {
                        if (root._kind !== "animation")
                            return "";
                        switch (root._packInfo.eventClass) {
                        case "desktop":
                            return PlacementI18n.i18nc("@info animation preview caption", "The desktop changes to the next one and back");
                        case "geometry":
                            return PlacementI18n.i18nc("@info animation preview caption", "A window moves to a new place");
                        case "move":
                            return PlacementI18n.i18nc("@info animation preview caption", "The user drags a window");
                        case "tab":
                            return PlacementI18n.i18nc("@info animation preview caption", "A tab takes the place of another tab");
                        case "strip":
                            return PlacementI18n.i18nc("@info animation preview caption", "A row of windows scrolls and stops");
                        default:
                            return PlacementI18n.i18nc("@info animation preview caption", "A window opens, goes down, comes back and closes");
                        }
                    }
                    textFormat: Text.PlainText
                    color: Theme.muted
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textCaption
                    font.weight: Metrics.weightBody
                }

                Style.CheckBox {
                    id: focusedChoice

                    visible: root._kind === "decoration"
                    checked: true
                    text: PlacementI18n.i18nc("@option:check decoration preview", "Focused")
                }

                Row {
                    visible: root._kind === "pointer"
                    spacing: Metrics.space16

                    Style.CheckBox {
                        id: pauseChoice

                        text: PlacementI18n.i18nc("@option:check pointer preview", "Pause")
                    }

                    Style.CheckBox {
                        id: cursorChoice

                        checked: true
                        text: PlacementI18n.i18nc("@option:check pointer preview", "Show cursor")
                    }
                }

                InlineMessage {
                    width: parent.width
                    visible: root._kind === "decoration" && root._packInfo.needsBackdrop === true
                    kind: "info"
                    text: PlacementI18n.i18nc("@info decoration preview limitation", "This pack samples whatever sits behind the window. The preview stands your wallpaper in for the real windows.")
                }

                InlineMessage {
                    width: parent.width
                    visible: root._packInfo.audio === true && root._previewController !== null && root._previewController.audioVisualizerEnabled === false
                    kind: "info"
                    text: PlacementI18n.i18nc("@info shader preview limitation", "This pack reacts to audio. Turn on Audio spectrum in General settings to see it move.")
                }

                PointerPackNotices {
                    width: parent.width
                    previewController: root._kind === "pointer" ? root._previewController : null
                    packId: root._kind === "pointer" ? root.packId : ""
                }
            }
        }
    }

    Component {
        id: zonePreview

        ZonePackPreview {
            previewController: root._previewController
            packId: root.packId
            params: root._values
            active: root.opened
            animating: root._appActive
        }
    }

    Component {
        id: packPreview

        PackPreview {
            previewKind: root._kind
            previewController: root._previewController
            packId: root.packId
            params: root._values
            active: root.opened
            animating: root._appActive && !(root._kind === "pointer" && pauseChoice.checked)
            focused: focusedChoice.checked
            showCursor: cursorChoice.checked
            bare: true
        }
    }

    LibraryQuestion {
        id: presetName

        host: root.host
        title: PlacementI18n.i18nc("@title:window", "Save Preset")
        acceptText: PlacementI18n.i18nc("@action:button", "Save")
        asksName: true
        nameLabel: PlacementI18n.i18nc("@info:placeholder", "Preset name")
        nameUsable: name => root._presetBridge !== null && root._presetBridge.canUsePresetName(name)
        onConfirmed: name => root._savePreset(name)
    }

    LibraryQuestion {
        id: deleteQuestion

        objectName: "libraryDeletePack"
        host: root.host
        title: PlacementI18n.i18nc("@title:window %1 is the name of a pack", "Delete %1?", card.title)
        acceptText: PlacementI18n.i18n("Delete")
        defaultAnswer: "reject"
        onConfirmed: root._delete()
    }

    FileDialog {
        id: imageDialog

        property string parameter

        title: PlacementI18n.i18nc("@title:window", "Select Image")
        fileMode: FileDialog.OpenFile
        nameFilters: [PlacementI18n.i18nc("@item:inlistbox image file filter", "Images (*.png *.jpg *.jpeg *.bmp *.webp)")]
        onAccepted: root._setValue(imageDialog.parameter, FileUrl.toLocalFile(selectedFile))
    }
}
