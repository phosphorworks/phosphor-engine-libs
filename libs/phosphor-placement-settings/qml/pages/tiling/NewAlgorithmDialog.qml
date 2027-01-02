// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Window
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import "../../js/FocusReason.js" as FocusReason
import "../../js/WizardUtils.js" as WizardUtils
import "../../js/AlgorithmCapabilities.js" as AlgoCaps
import org.phosphor.placementsettings

// Multi-step modal wizard for creating a new Luau tiling algorithm.
// Step 1: Choose a base template (live algorithm previews).
// Step 2: Configure name, capabilities, and review live preview.
Item {
    id: root

    required property QtObject library
    required property QtObject algorithms

    readonly property Item _overlay: T.Overlay.overlay
    readonly property alias opened: popup.opened

    property int currentStep: 0
    property string baseTemplate: "blank"
    property bool supportsMasterCount: false
    property bool supportsSplitRatio: false
    property bool producesOverlappingZones: false
    property bool supportsMemory: false
    property bool supportsScriptState: false
    property bool supportsSingleWindow: false
    property bool retileOnFocus: false
    property bool openInEditor: true
    property string errorText: ""
    property string _previousAutoName: ""
    // The reason with which the card takes the focus from the button "Back".
    property int _backFocusReason: Qt.OtherFocusReason
    property bool _creating: false
    property Item _returnFocusTarget: null

    readonly property real screenAspectRatio: WizardUtils.clampedScreenAspectRatio(root.Screen.width, root.Screen.height)

    readonly property var _curatedTemplates: [
        {
            "name": PlacementI18n.i18n("Blank"),
            "id": "blank",
            "desc": PlacementI18n.i18n("Minimal skeleton to implement yourself")
        },
        {
            "name": PlacementI18n.i18n("Master + Stack"),
            "id": "master-stack",
            "desc": PlacementI18n.i18n("Large master area with stacked windows")
        },
        {
            "name": PlacementI18n.i18n("Grid"),
            "id": "grid",
            "desc": PlacementI18n.i18n("Equal-sized NxM grid layout")
        },
        {
            "name": PlacementI18n.i18n("Binary Split"),
            "id": "bsp",
            "desc": PlacementI18n.i18n("Balanced recursive BSP splitting")
        },
        {
            "name": PlacementI18n.i18n("Aligned Grid"),
            "id": "aligned-grid",
            "desc": PlacementI18n.i18n("Resize-aware grid that moves whole rows and columns")
        },
        {
            "name": PlacementI18n.i18n("Dwindle (Memory)"),
            "id": "dwindle-memory",
            "desc": PlacementI18n.i18n("Remembers split positions when you resize a split")
        },
        {
            "name": PlacementI18n.i18n("Cluster"),
            "id": "cluster",
            "desc": PlacementI18n.i18n("Groups windows by application, with custom parameters")
        },
        {
            "name": PlacementI18n.i18n("Theater"),
            "id": "theater",
            "desc": PlacementI18n.i18n("Spotlight that follows focus, with windows on side rails")
        },
        {
            "name": PlacementI18n.i18n("Deck"),
            "id": "deck",
            "desc": PlacementI18n.i18n("Focused window on the left with the rest peeking from the right edge")
        }
    ]

    readonly property var selectedTemplate: {
        for (let i = 0; i < root._curatedTemplates.length; ++i) {
            if (root._curatedTemplates[i].id === root.baseTemplate)
                return root._curatedTemplates[i];
        }
        return root._curatedTemplates[0];
    }

    objectName: "newAlgorithmDialog"
    width: 0
    height: 0

    function open(): void {
        root._returnFocusTarget = Window.activeFocusItem;
        popup.open();
    }

    function close(): void {
        popup.close();
    }

    function selectTemplate(templateData: var): void {
        if (!templateData)
            return;
        root.errorText = "";
        root.baseTemplate = templateData.id;
        if (nameField.text === "" || nameField.text === root._previousAutoName) {
            const autoName = PlacementI18n.i18n("My %1", templateData.name);
            nameField.text = autoName;
            root._previousAutoName = autoName;
        }
    }

    function _submitCreate(): void {
        if (!popup.opened || root._creating)
            return;
        const trimmedName = nameField.text.trim();
        if (trimmedName.length === 0)
            return;
        root._creating = true;
        root.errorText = "";
        const result = root.library.createAlgorithm(trimmedName, root.baseTemplate, {
            "supportsMasterCount": root.supportsMasterCount,
            "supportsSplitRatio": root.supportsSplitRatio,
            "producesOverlappingZones": root.producesOverlappingZones,
            "supportsMemory": root.supportsMemory,
            "supportsScriptState": root.supportsScriptState,
            "supportsSingleWindow": root.supportsSingleWindow,
            "retileOnFocus": root.retileOnFocus
        });
        if (result && result.length > 0) {
            if (root.openInEditor)
                root.library.openAlgorithm(result);
            popup.close();
        } else {
            root._creating = false;
        }
    }

    function _focusNameFieldLater(): void {
        if (!root || !popup.opened || root.currentStep !== 1)
            return;
        nameField.forceActiveFocus();
    }

    function _focusDialogCardLater(): void {
        if (!root || !popup.opened || root.currentStep !== 0)
            return;
        dialogCard.forceActiveFocus(root._backFocusReason);
    }

    onCurrentStepChanged: {
        stepFlickable.contentY = 0;
        if (!popup.opened)
            return;
        if (root.currentStep === 1)
            Qt.callLater(root._focusNameFieldLater);
        else if (root.currentStep === 0)
            Qt.callLater(root._focusDialogCardLater);
    }

    Connections {
        target: root.library

        function onAlgorithmOperationFailed(reason) {
            if (popup.opened)
                root.errorText = reason;
        }
    }

    T.Popup {
        id: popup

        objectName: "newAlgorithmPopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: root._overlay ?? root
        anchors.centerIn: parent
        width: {
            const host = root._overlay ?? parent;
            const preferred = 660;
            return Math.min(preferred, host && host.width > 0 ? Math.max(360, host.width - 2 * Metrics.pageMargin) : preferred);
        }
        height: {
            const host = root._overlay ?? parent;
            return Math.min(dialogCard.implicitHeight, host && host.height > 0 ? Math.max(300, host.height - 2 * Metrics.pageMargin) : dialogCard.implicitHeight);
        }

        onVisibleChanged: PlacementWindow.holdHistoryInput(root, popup, visible)
        Component.onDestruction: PlacementWindow.holdHistoryInput(root, popup, false)

        onOpened: {
            root.currentStep = 0;
            root.baseTemplate = "blank";
            nameField.clear();
            root._previousAutoName = "";
            root.supportsMasterCount = false;
            root.supportsSplitRatio = false;
            root.producesOverlappingZones = false;
            root.supportsMemory = false;
            root.supportsScriptState = false;
            root.supportsSingleWindow = false;
            root.retileOnFocus = false;
            root.openInEditor = true;
            root._creating = false;
            root.errorText = "";
            stepFlickable.contentY = 0;
            dialogCard.forceActiveFocus();
        }
        onClosed: {
            root._creating = false;
            root.errorText = "";
            const restoreTarget = root._returnFocusTarget;
            root._returnFocusTarget = null;
            if (restoreTarget && restoreTarget.visible && restoreTarget.enabled)
                restoreTarget.forceActiveFocus(Qt.OtherFocusReason);
        }

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: dialogCard

            readonly property real _maxBodyHeight: {
                const host = root._overlay ?? popup.parent;
                const avail = host && host.height > 0 ? Math.max(140, host.height - 2 * Metrics.pageMargin - 176) : 500;
                return avail;
            }

            objectName: "newAlgorithmCard"
            width: popup.width
            title: PlacementI18n.i18nc("@title:window", "New Algorithm")
            acceptText: root.currentStep === 0 ? PlacementI18n.i18n("Next") : PlacementI18n.i18n("Create Algorithm")
            acceptEnabled: root.currentStep === 0 ? true : (nameField.text.trim().length > 0 && !root._creating)
            rejectText: PlacementI18n.i18n("Cancel")
            extraText: root.currentStep === 1 ? PlacementI18n.i18n("Back") : ""
            onExtraClicked: {
                root.errorText = "";
                root._backFocusReason = FocusReason.handOn(dialogCard.Window.activeFocusItem);
                root.currentStep = 0;
            }
            onRejected: popup.close()
            onAccepted: {
                if (!popup.opened)
                    return;
                if (root.currentStep === 0) {
                    root.currentStep = 1;
                    return;
                }
                root._submitCreate();
            }

            Stepper {
                anchors.horizontalCenter: parent.horizontalCenter
                steps: [PlacementI18n.i18n("Template"), PlacementI18n.i18n("Configure")]
                current: root.currentStep
            }

            Flickable {
                id: stepFlickable

                width: parent.width
                height: Math.min(stepContent.implicitHeight, dialogCard._maxBodyHeight)
                contentWidth: width
                contentHeight: stepContent.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds

                T.ScrollIndicator.vertical: Style.ScrollIndicator {}

                Item {
                    id: stepContent

                    width: stepFlickable.width
                    implicitHeight: root.currentStep === 0 ? stepOneColumn.implicitHeight : stepTwoColumn.implicitHeight

                    // ── Step 1: Template picker ──────────────────────────────────
                    Column {
                        id: stepOneColumn

                        width: parent.width
                        visible: root.currentStep === 0
                        spacing: Metrics.space12

                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: PlacementI18n.i18n("Choose a starting point")
                            textFormat: Text.PlainText
                            color: Theme.muted
                            font.family: Metrics.fontUi
                            font.pixelSize: Metrics.textBody
                            font.weight: Metrics.weightStrong
                        }

                        Grid {
                            id: templateGrid

                            readonly property int cols: 3
                            readonly property real tileWidth: Math.max(0, Math.floor((width - (cols - 1) * Metrics.space8) / cols))

                            width: parent.width
                            columns: cols
                            spacing: Metrics.space8

                            Repeater {
                                model: root._curatedTemplates

                                Rectangle {
                                    id: templateTile

                                    required property var modelData
                                    readonly property bool selected: root.baseTemplate === templateTile.modelData.id
                                    readonly property string _catalogDesc: AlgoCaps.description(AlgoCaps.capabilitiesFor(root.algorithms ? root.algorithms.availableAlgorithms : [], templateTile.modelData.id))
                                    readonly property string _desc: templateTile._catalogDesc !== "" ? templateTile._catalogDesc : templateTile.modelData.desc

                                    objectName: "templateCard_" + templateTile.modelData.id
                                    width: templateGrid.tileWidth
                                    height: 124
                                    radius: Metrics.radiusCard
                                    color: templateTile.selected ? Theme.tint(Theme.accent, 0.14) : (tileHover.hovered ? Theme.hover : Theme.card)
                                    border.width: templateTile.selected ? Metrics.markEdge : Metrics.lineWidth
                                    border.color: templateTile.selected ? Theme.accent : Theme.line
                                    activeFocusOnTab: true

                                    Accessible.role: Accessible.RadioButton
                                    Accessible.name: templateTile.modelData.name
                                    Accessible.description: templateTile._desc
                                    Accessible.checked: templateTile.selected

                                    Behavior on color {
                                        Tint {}
                                    }

                                    FocusRing {
                                        target: templateTile
                                        around: templateTile.radius
                                        visible: templateTile.activeFocus
                                    }

                                    HoverHandler {
                                        id: tileHover
                                    }

                                    Keys.onSpacePressed: event => {
                                        root.selectTemplate(templateTile.modelData);
                                        event.accepted = true;
                                    }

                                    MouseArea {
                                        anchors.fill: parent
                                        onClicked: {
                                            root.selectTemplate(templateTile.modelData);
                                            templateTile.forceActiveFocus();
                                        }
                                        onDoubleClicked: {
                                            root.selectTemplate(templateTile.modelData);
                                            root.currentStep = 1;
                                        }
                                    }

                                    Column {
                                        anchors.fill: parent
                                        anchors.margins: Metrics.space8
                                        spacing: Metrics.space6

                                        Rectangle {
                                            width: parent.width
                                            height: 62
                                            radius: Metrics.radiusInner
                                            color: Theme.desktop

                                            AlgorithmPreview {
                                                anchors.fill: parent
                                                anchors.margins: Metrics.space4
                                                visible: templateTile.modelData.id !== "blank"
                                                algorithmId: (popup.opened && templateTile.modelData.id !== "blank") ? templateTile.modelData.id : ""
                                                windowCount: 4
                                                appSettings: root.algorithms
                                            }

                                            Icon {
                                                anchors.centerIn: parent
                                                visible: templateTile.modelData.id === "blank"
                                                name: "code"
                                                size: 28
                                                color: templateTile.selected ? Theme.accent : Theme.muted
                                            }
                                        }

                                        Text {
                                            width: parent.width
                                            text: templateTile.modelData.name
                                            textFormat: Text.PlainText
                                            elide: Text.ElideRight
                                            color: Theme.text
                                            font.family: Metrics.fontUi
                                            font.pixelSize: Metrics.textLabel
                                            font.weight: templateTile.selected ? Metrics.weightStrong : Metrics.weightBody
                                        }

                                        Text {
                                            width: parent.width
                                            text: templateTile._desc
                                            textFormat: Text.PlainText
                                            elide: Text.ElideRight
                                            color: Theme.muted
                                            font.family: Metrics.fontUi
                                            font.pixelSize: Metrics.textCaption
                                            font.weight: Metrics.weightBody
                                        }
                                    }
                                }
                            }
                        }

                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: PlacementI18n.i18n("Double-click a template to skip ahead")
                            textFormat: Text.PlainText
                            color: Theme.muted
                            font.family: Metrics.fontUi
                            font.pixelSize: Metrics.textCaption
                            font.weight: Metrics.weightBody
                        }
                    }

                    // ── Step 2: Configure ────────────────────────────────────────
                    Column {
                        id: stepTwoColumn

                        width: parent.width
                        visible: root.currentStep === 1
                        spacing: Metrics.space12

                        // Preview matching monitor aspect ratio
                        Rectangle {
                            id: stepTwoPreviewFrame

                            readonly property real previewW: Math.min(parent.width, 320)
                            readonly property real previewH: Math.max(96, Math.min(168, Math.round(previewW / root.screenAspectRatio)))

                            anchors.horizontalCenter: parent.horizontalCenter
                            width: previewW
                            height: previewH
                            radius: Metrics.radiusCard
                            color: Theme.desktop
                            border.width: Metrics.lineWidth
                            border.color: Theme.line

                            AlgorithmPreview {
                                anchors.fill: parent
                                anchors.margins: Metrics.space8
                                anchors.bottomMargin: 32
                                visible: root.baseTemplate !== "blank"
                                algorithmId: (popup.opened && root.baseTemplate !== "blank") ? root.baseTemplate : ""
                                appSettings: root.algorithms
                                windowCount: 6
                            }

                            Column {
                                anchors.centerIn: parent
                                anchors.verticalCenterOffset: -12
                                visible: root.baseTemplate === "blank"
                                spacing: Metrics.space4

                                Icon {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    name: "code"
                                    size: 28
                                    color: Theme.muted
                                }

                                Text {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    text: PlacementI18n.i18n("Blank skeleton")
                                    textFormat: Text.PlainText
                                    color: Theme.muted
                                    font.family: Metrics.fontUi
                                    font.pixelSize: Metrics.textCaption
                                    font.weight: Metrics.weightBody
                                }
                            }

                            Chip {
                                anchors.horizontalCenter: parent.horizontalCenter
                                anchors.bottom: parent.bottom
                                anchors.bottomMargin: Metrics.space6
                                text: root.selectedTemplate.name
                            }
                        }

                        // Name field
                        Column {
                            width: parent.width
                            spacing: Metrics.space6

                            Text {
                                text: PlacementI18n.i18n("Algorithm Name")
                                textFormat: Text.PlainText
                                color: Theme.muted
                                font.family: Metrics.fontUi
                                font.pixelSize: Metrics.textLabel
                                font.weight: Metrics.weightStrong
                            }

                            Style.TextField {
                                id: nameField

                                objectName: "newAlgorithmNameField"
                                width: parent.width
                                placeholderText: PlacementI18n.i18n("My Algorithm")
                                Accessible.name: PlacementI18n.i18n("Algorithm name")
                                errorText: root.errorText
                                onTextEdited: root.errorText = ""
                                Keys.onReturnPressed: event => {
                                    if (!event.isAutoRepeat && popup.opened && nameField.text.trim().length > 0 && !root._creating)
                                        root._submitCreate();
                                    event.accepted = true;
                                }
                                Keys.onEnterPressed: event => {
                                    if (!event.isAutoRepeat && popup.opened && nameField.text.trim().length > 0 && !root._creating)
                                        root._submitCreate();
                                    event.accepted = true;
                                }
                            }
                        }

                        // Capabilities
                        Column {
                            width: parent.width
                            spacing: Metrics.space8

                            Row {
                                width: parent.width
                                spacing: Metrics.space8

                                Text {
                                    id: capabilitiesHeading

                                    text: PlacementI18n.i18n("Capabilities")
                                    textFormat: Text.PlainText
                                    color: Theme.muted
                                    font.family: Metrics.fontUi
                                    font.pixelSize: Metrics.textLabel
                                    font.weight: Metrics.weightStrong
                                }

                                Text {
                                    anchors.baseline: capabilitiesHeading.baseline
                                    width: Math.max(0, parent.width - capabilitiesHeading.implicitWidth - parent.spacing)
                                    elide: Text.ElideRight
                                    text: PlacementI18n.i18n("(editable later in the .luau file)")
                                    textFormat: Text.PlainText
                                    color: Theme.muted
                                    font.family: Metrics.fontUi
                                    font.pixelSize: Metrics.textCaption
                                    font.weight: Metrics.weightBody
                                }
                            }

                            Text {
                                width: parent.width
                                visible: root.baseTemplate !== "blank"
                                wrapMode: Text.WordWrap
                                text: PlacementI18n.i18n("Capabilities are inherited from the template so its layout code keeps working.")
                                textFormat: Text.PlainText
                                color: Theme.muted
                                font.family: Metrics.fontUi
                                font.pixelSize: Metrics.textLabel
                                font.weight: Metrics.weightBody
                            }

                            Grid {
                                width: parent.width
                                visible: root.baseTemplate === "blank"
                                columns: 2
                                columnSpacing: Metrics.space16
                                rowSpacing: Metrics.space6

                                Style.CheckBox {
                                    id: capMasterCount

                                    objectName: "capMasterCountCheck"
                                    text: PlacementI18n.i18n("Master count")
                                    Accessible.description: PlacementI18n.i18n("Configurable master/center windows")
                                    onToggled: root.supportsMasterCount = checked

                                    Style.ToolTip {
                                        visible: capMasterCount.hovered
                                        delay: 500
                                        text: PlacementI18n.i18n("Configurable master/center windows")
                                    }

                                    Binding {
                                        target: capMasterCount
                                        property: "checked"
                                        value: root.supportsMasterCount
                                        restoreMode: Binding.RestoreNone
                                    }
                                }

                                Style.CheckBox {
                                    id: capSplitRatio

                                    objectName: "capSplitRatioCheck"
                                    text: PlacementI18n.i18n("Split ratio")
                                    Accessible.description: PlacementI18n.i18n("Adjustable master/stack ratio")
                                    onToggled: root.supportsSplitRatio = checked

                                    Style.ToolTip {
                                        visible: capSplitRatio.hovered
                                        delay: 500
                                        text: PlacementI18n.i18n("Adjustable master/stack ratio")
                                    }

                                    Binding {
                                        target: capSplitRatio
                                        property: "checked"
                                        value: root.supportsSplitRatio
                                        restoreMode: Binding.RestoreNone
                                    }
                                }

                                Style.CheckBox {
                                    id: capOverlapping

                                    objectName: "capOverlappingCheck"
                                    text: PlacementI18n.i18n("Overlapping zones")
                                    Accessible.description: PlacementI18n.i18n("Zones can overlap each other")
                                    onToggled: root.producesOverlappingZones = checked

                                    Style.ToolTip {
                                        visible: capOverlapping.hovered
                                        delay: 500
                                        text: PlacementI18n.i18n("Zones can overlap each other")
                                    }

                                    Binding {
                                        target: capOverlapping
                                        property: "checked"
                                        value: root.producesOverlappingZones
                                        restoreMode: Binding.RestoreNone
                                    }
                                }

                                Style.CheckBox {
                                    id: capMemory

                                    objectName: "capMemoryCheck"
                                    text: PlacementI18n.i18n("Persistent memory")
                                    Accessible.description: PlacementI18n.i18n("Remembers positions across changes")
                                    onToggled: root.supportsMemory = checked

                                    Style.ToolTip {
                                        visible: capMemory.hovered
                                        delay: 500
                                        text: PlacementI18n.i18n("Remembers positions across changes")
                                    }

                                    Binding {
                                        target: capMemory
                                        property: "checked"
                                        value: root.supportsMemory
                                        restoreMode: Binding.RestoreNone
                                    }
                                }

                                Style.CheckBox {
                                    id: capScriptState

                                    objectName: "capScriptStateCheck"
                                    text: PlacementI18n.i18n("Script state")
                                    Accessible.description: PlacementI18n.i18n("Keeps a persistent state table across retiles")
                                    onToggled: root.supportsScriptState = checked

                                    Style.ToolTip {
                                        visible: capScriptState.hovered
                                        delay: 500
                                        text: PlacementI18n.i18n("Keeps a persistent state table across retiles")
                                    }

                                    Binding {
                                        target: capScriptState
                                        property: "checked"
                                        value: root.supportsScriptState
                                        restoreMode: Binding.RestoreNone
                                    }
                                }

                                Style.CheckBox {
                                    id: capSingleWindow

                                    objectName: "capSingleWindowCheck"
                                    text: PlacementI18n.i18n("Single window")
                                    Accessible.description: PlacementI18n.i18n("Lays out a lone window itself instead of filling the screen")
                                    onToggled: root.supportsSingleWindow = checked

                                    Style.ToolTip {
                                        visible: capSingleWindow.hovered
                                        delay: 500
                                        text: PlacementI18n.i18n("Lays out a lone window itself instead of filling the screen")
                                    }

                                    Binding {
                                        target: capSingleWindow
                                        property: "checked"
                                        value: root.supportsSingleWindow
                                        restoreMode: Binding.RestoreNone
                                    }
                                }

                                Style.CheckBox {
                                    id: capRetileOnFocus

                                    objectName: "capRetileOnFocusCheck"
                                    text: PlacementI18n.i18n("Follows focus")
                                    Accessible.description: PlacementI18n.i18n("Reflows when focus moves between tiled windows")
                                    onToggled: root.retileOnFocus = checked

                                    Style.ToolTip {
                                        visible: capRetileOnFocus.hovered
                                        delay: 500
                                        text: PlacementI18n.i18n("Reflows when focus moves between tiled windows")
                                    }

                                    Binding {
                                        target: capRetileOnFocus
                                        property: "checked"
                                        value: root.retileOnFocus
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }
                        }

                        // Open in editor option
                        Style.CheckBox {
                            id: openInEditorCheck

                            objectName: "openInEditorCheck"
                            text: PlacementI18n.i18n("Open in text editor after creation")
                            onToggled: root.openInEditor = checked

                            Binding {
                                target: openInEditorCheck
                                property: "checked"
                                value: root.openInEditor
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }
        }
    }
}
