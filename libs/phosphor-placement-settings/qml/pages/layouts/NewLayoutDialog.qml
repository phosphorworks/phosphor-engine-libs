// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import "../../js/FocusReason.js" as FocusReason
import "../../js/WizardUtils.js" as WizardUtils
import org.phosphor.placementsettings

// Multi-step modal wizard for creating a new snapping layout:
// Step 0: Choose a template from a visual grid of zone previews
// Step 1: Configure name, aspect ratio, and editor launch option
Item {
    id: root

    readonly property Item _overlay: T.Overlay.overlay

    required property QtObject library
    property int currentStep: 0
    property string selectedType: "custom"
    property int selectedAspectRatio: -1
    property bool openInEditor: true
    property string _previousAutoName: ""
    // The reason with which the card takes the focus from the button "Back".
    property int _backFocusReason: Qt.OtherFocusReason
    property bool _creating: false
    property string _errorText: ""
    property Item _returnFocusTarget: null

    readonly property bool opened: dialogPopup.opened
    readonly property real screenAspectRatio: WizardUtils.clampedScreenAspectRatio(root.Screen.width, root.Screen.height)

    readonly property var templates: [
        {
            "name": PlacementI18n.i18n("Blank Canvas"),
            "type": "custom",
            "desc": PlacementI18n.i18n("Start from scratch in the editor"),
            "zones": [
                {
                    "relativeGeometry": {
                        "x": 0,
                        "y": 0,
                        "width": 1,
                        "height": 1
                    },
                    "zoneNumber": 1
                }
            ]
        },
        {
            "name": PlacementI18n.i18n("Columns"),
            "type": "columns",
            "desc": PlacementI18n.i18n("Two equal vertical columns"),
            "zones": [
                {
                    "relativeGeometry": {
                        "x": 0,
                        "y": 0,
                        "width": 0.5,
                        "height": 1
                    },
                    "zoneNumber": 1
                },
                {
                    "relativeGeometry": {
                        "x": 0.5,
                        "y": 0,
                        "width": 0.5,
                        "height": 1
                    },
                    "zoneNumber": 2
                }
            ]
        },
        {
            "name": PlacementI18n.i18n("Rows"),
            "type": "rows",
            "desc": PlacementI18n.i18n("Two equal horizontal rows"),
            "zones": [
                {
                    "relativeGeometry": {
                        "x": 0,
                        "y": 0,
                        "width": 1,
                        "height": 0.5
                    },
                    "zoneNumber": 1
                },
                {
                    "relativeGeometry": {
                        "x": 0,
                        "y": 0.5,
                        "width": 1,
                        "height": 0.5
                    },
                    "zoneNumber": 2
                }
            ]
        },
        {
            "name": PlacementI18n.i18n("Grid"),
            "type": "grid",
            "desc": PlacementI18n.i18n("2\u00d72 equal quadrants"),
            "zones": [
                {
                    "relativeGeometry": {
                        "x": 0,
                        "y": 0,
                        "width": 0.5,
                        "height": 0.5
                    },
                    "zoneNumber": 1
                },
                {
                    "relativeGeometry": {
                        "x": 0.5,
                        "y": 0,
                        "width": 0.5,
                        "height": 0.5
                    },
                    "zoneNumber": 2
                },
                {
                    "relativeGeometry": {
                        "x": 0,
                        "y": 0.5,
                        "width": 0.5,
                        "height": 0.5
                    },
                    "zoneNumber": 3
                },
                {
                    "relativeGeometry": {
                        "x": 0.5,
                        "y": 0.5,
                        "width": 0.5,
                        "height": 0.5
                    },
                    "zoneNumber": 4
                }
            ]
        },
        {
            "name": PlacementI18n.i18n("Priority"),
            "type": "priority",
            "desc": PlacementI18n.i18n("Large main + secondary stack"),
            "zones": [
                {
                    "relativeGeometry": {
                        "x": 0,
                        "y": 0,
                        "width": 0.667,
                        "height": 1
                    },
                    "zoneNumber": 1
                },
                {
                    "relativeGeometry": {
                        "x": 0.667,
                        "y": 0,
                        "width": 0.333,
                        "height": 0.5
                    },
                    "zoneNumber": 2
                },
                {
                    "relativeGeometry": {
                        "x": 0.667,
                        "y": 0.5,
                        "width": 0.333,
                        "height": 0.5
                    },
                    "zoneNumber": 3
                }
            ]
        },
        {
            "name": PlacementI18n.i18n("Focus"),
            "type": "focus",
            "desc": PlacementI18n.i18n("Center panel + side panels"),
            "zones": [
                {
                    "relativeGeometry": {
                        "x": 0,
                        "y": 0,
                        "width": 0.2,
                        "height": 1
                    },
                    "zoneNumber": 1
                },
                {
                    "relativeGeometry": {
                        "x": 0.2,
                        "y": 0,
                        "width": 0.6,
                        "height": 1
                    },
                    "zoneNumber": 2
                },
                {
                    "relativeGeometry": {
                        "x": 0.8,
                        "y": 0,
                        "width": 0.2,
                        "height": 1
                    },
                    "zoneNumber": 3
                }
            ]
        }
    ]

    readonly property var selectedTemplate: {
        for (let i = 0; i < templates.length; ++i) {
            if (templates[i].type === root.selectedType)
                return templates[i];
        }
        return templates[0];
    }

    readonly property var _aspectRatioOptions: [
        {
            "value": 0,
            "text": PlacementI18n.i18n("Any")
        },
        {
            "value": 1,
            "text": "16:9"
        },
        {
            "value": 2,
            "text": "21:9"
        },
        {
            "value": 3,
            "text": "32:9"
        },
        {
            "value": 4,
            "text": PlacementI18n.i18n("Portrait")
        }
    ]

    function _previewWindows(zones: var, lit: bool): var {
        const list = zones || [];
        const out = [];
        for (let i = 0; i < list.length; ++i) {
            const z = list[i];
            const g = (z && z.relativeGeometry) ? z.relativeGeometry : ({});
            out.push({
                "x": Number(g.x || 0),
                "y": Number(g.y || 0),
                "w": Number(g.width || 0),
                "h": Number(g.height || 0),
                "label": String(z && z.zoneNumber !== undefined ? z.zoneNumber : (i + 1)),
                "selected": lit
            });
        }
        return out;
    }

    function open(): void {
        if (dialogPopup.opened)
            return;
        root._returnFocusTarget = root.Window.activeFocusItem ?? null;
        root.currentStep = 0;
        root.selectedType = "custom";
        root.selectedAspectRatio = -1;
        root.openInEditor = true;
        nameField.text = "";
        root._previousAutoName = "";
        root._creating = false;
        root._errorText = "";
        bodyFlick.contentY = 0;
        dialogPopup.open();
    }

    function close(): void {
        if (dialogPopup.opened)
            dialogPopup.close();
    }

    function selectTemplate(templateData: var): void {
        if (!templateData)
            return;
        root.selectedType = String(templateData.type || "custom");
        root._errorText = "";
        if (nameField.text === "" || nameField.text === root._previousAutoName) {
            const autoName = PlacementI18n.i18n("My %1 Layout", templateData.name);
            nameField.text = autoName;
            root._previousAutoName = autoName;
        }
    }

    function _submitCreate(): void {
        if (!dialogPopup.opened || root._creating)
            return;
        const trimmed = nameField.text.trim();
        if (trimmed.length === 0)
            return;
        root._creating = true;
        root._errorText = "";
        root.library.createLayout(trimmed, root.selectedType, root.selectedAspectRatio, root.openInEditor);
    }

    onCurrentStepChanged: {
        bodyFlick.contentY = 0;
        if (!dialogPopup.opened)
            return;
        if (root.currentStep === 1)
            nameField.forceActiveFocus();
        else
            dialogCard.forceActiveFocus(root._backFocusReason);
    }

    Connections {
        target: root.library

        function onLayoutCreateFinished(ok, error) {
            if (!root._creating)
                return;
            if (ok) {
                root._creating = false;
                root.close();
            } else {
                root._creating = false;
                if (dialogPopup.opened)
                    root._errorText = error && error.length > 0 ? error : PlacementI18n.i18n("Could not create the layout.");
            }
        }
    }

    T.Popup {
        id: dialogPopup

        objectName: "newLayoutDialogPopup"
        parent: root._overlay ?? root
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round((parent.height - height) / 2) : 0
        width: parent ? Math.max(0, Math.min(640, parent.width - 2 * Metrics.space24)) : 640
        height: parent ? Math.min(dialogCard.implicitHeight, Math.max(0, parent.height - 2 * Metrics.space24)) : Math.min(dialogCard.implicitHeight, 680)
        padding: 0
        margins: Metrics.space8
        modal: true
        dim: true
        focus: true
        closePolicy: root._creating ? T.Popup.NoAutoClose : T.Popup.CloseOnEscape

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        background: Item {}

        onVisibleChanged: PlacementWindow.holdHistoryInput(root, dialogPopup, visible)
        onOpened: {
            bodyFlick.contentY = 0;
            dialogCard.forceActiveFocus();
        }
        onClosed: {
            root._creating = false;
            root._errorText = "";
            const restoreTarget = root._returnFocusTarget;
            root._returnFocusTarget = null;
            if (restoreTarget && restoreTarget.parent && restoreTarget.visible && restoreTarget.enabled)
                restoreTarget.forceActiveFocus();
        }
        Component.onDestruction: PlacementWindow.holdHistoryInput(root, dialogPopup, false)

        contentItem: DialogCard {
            id: dialogCard

            objectName: "newLayoutDialogCard"
            width: dialogPopup.availableWidth
            title: PlacementI18n.i18nc("@title:window", "New Layout")
            acceptText: root.currentStep === 0 ? PlacementI18n.i18n("Next") : PlacementI18n.i18n("Create Layout")
            acceptEnabled: root.currentStep === 0 ? !root._creating : (nameField.text.trim().length > 0 && !root._creating)
            rejectText: PlacementI18n.i18n("Cancel")
            extraText: root.currentStep === 1 ? PlacementI18n.i18n("Back") : ""
            enabled: !root._creating

            onAccepted: {
                if (!dialogPopup.opened)
                    return;
                if (root.currentStep === 0) {
                    root.currentStep = 1;
                    return;
                }
                root._submitCreate();
            }
            onExtraClicked: {
                if (!dialogPopup.opened || root._creating)
                    return;
                root._errorText = "";
                root._backFocusReason = FocusReason.handOn(dialogCard.Window.activeFocusItem);
                root.currentStep = 0;
                bodyFlick.contentY = 0;
            }
            onRejected: {
                if (!root._creating)
                    root.close();
            }

            Stepper {
                objectName: "newLayoutStepper"
                anchors.horizontalCenter: parent.horizontalCenter
                steps: [PlacementI18n.i18n("Template"), PlacementI18n.i18n("Configure")]
                current: root.currentStep
            }

            Rectangle {
                width: parent.width
                height: Metrics.lineWidth
                color: Theme.line
            }

            Flickable {
                id: bodyFlick

                readonly property real _maxBodyHeight: {
                    const hostH = dialogPopup.parent ? dialogPopup.parent.height : 720;
                    const errH = errorBanner.visible ? (errorBanner.implicitHeight + Metrics.gapLoose) : 0;
                    return Math.max(0, hostH - 2 * Metrics.space24 - 180 - errH);
                }

                objectName: "newLayoutBodyFlickable"
                width: parent.width
                height: Math.min(contentHeight, _maxBodyHeight)
                contentWidth: width
                contentHeight: stepContent.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.VerticalFlick

                Style.ScrollBar.vertical: Style.ScrollBar {}

                Column {
                    id: stepContent

                    width: bodyFlick.width
                    spacing: Metrics.gapLoose

                    // ── Step 0: Template picker ──────────────────────────────
                    Column {
                        objectName: "newLayoutStep0"
                        width: parent.width
                        visible: root.currentStep === 0
                        spacing: Metrics.gapLoose

                        Text {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            text: PlacementI18n.i18n("Choose a starting point")
                            textFormat: Text.PlainText
                            color: Theme.muted
                            font.family: Metrics.fontUi
                            font.pixelSize: Metrics.textBody
                            font.weight: Metrics.weightStrong
                        }

                        Grid {
                            id: templateGrid

                            readonly property real _cellWidth: Math.max(0, Math.floor((width - 2 * spacing) / 3))

                            width: parent.width
                            columns: 3
                            spacing: Metrics.space10

                            Repeater {
                                model: root.templates

                                delegate: T.AbstractButton {
                                    id: templateCard

                                    Keys.forwardTo: HeldKeys

                                    required property var modelData
                                    readonly property bool isSelected: root.selectedType === templateCard.modelData.type

                                    objectName: "templateCard_" + templateCard.modelData.type
                                    width: templateGrid._cellWidth
                                    implicitHeight: cardInner.implicitHeight + 2 * Metrics.space10
                                    padding: Metrics.space10
                                    hoverEnabled: true
                                    focusPolicy: Qt.StrongFocus
                                    activeFocusOnTab: true
                                    Accessible.role: Accessible.RadioButton
                                    Accessible.name: templateCard.modelData.name
                                    Accessible.description: templateCard.modelData.desc
                                    Accessible.checked: templateCard.isSelected

                                    Keys.onReturnPressed: event => {
                                        if (event.isAutoRepeat) {
                                            event.accepted = true;
                                            return;
                                        }
                                        event.accepted = true;
                                        root.selectTemplate(templateCard.modelData);
                                        root.currentStep = 1;
                                    }
                                    Keys.onEnterPressed: event => {
                                        if (event.isAutoRepeat) {
                                            event.accepted = true;
                                            return;
                                        }
                                        event.accepted = true;
                                        root.selectTemplate(templateCard.modelData);
                                        root.currentStep = 1;
                                    }

                                    onClicked: root.selectTemplate(templateCard.modelData)
                                    onDoubleClicked: {
                                        root.selectTemplate(templateCard.modelData);
                                        root.currentStep = 1;
                                    }

                                    background: Rectangle {
                                        radius: Metrics.radiusCard
                                        color: templateCard.isSelected ? Theme.selected : (templateCard.hovered ? Theme.hover : Theme.card)
                                        border.width: templateCard.isSelected ? Metrics.focusWidth : Metrics.lineWidth
                                        border.color: templateCard.isSelected ? Theme.accent : (templateCard.hovered ? Theme.tint(Theme.accent, 0.5) : Theme.line)

                                        Behavior on color {
                                            Tint {}
                                        }

                                        Behavior on border.color {
                                            Tint {}
                                        }

                                        FocusRing {
                                            target: templateCard
                                            around: parent.radius
                                        }
                                    }

                                    contentItem: Column {
                                        id: cardInner

                                        width: Math.max(0, templateCard.width - 2 * Metrics.space10)
                                        spacing: Metrics.space6

                                        Rectangle {
                                            width: parent.width
                                            height: Math.round(width * 9 / 16)
                                            radius: Metrics.radiusInner
                                            color: Theme.desktop
                                            border.width: Metrics.lineWidth
                                            border.color: templateCard.isSelected ? Theme.accent : Theme.line

                                            Loader {
                                                objectName: "templateCardPreviewLoader_" + templateCard.modelData.type
                                                anchors.fill: parent
                                                anchors.margins: Metrics.space4
                                                active: dialogPopup.opened && root.currentStep === 0 && width >= 24 && height >= 24

                                                sourceComponent: LayoutPreview {
                                                    anchors.fill: parent
                                                    windows: root._previewWindows(templateCard.modelData.zones, templateCard.isSelected || templateCard.hovered)
                                                    gap: Metrics.space2
                                                    windowColor: Theme.field
                                                }
                                            }
                                        }

                                        Text {
                                            width: parent.width
                                            text: templateCard.modelData.name
                                            textFormat: Text.PlainText
                                            elide: Text.ElideRight
                                            color: Theme.text
                                            font.family: Metrics.fontUi
                                            font.pixelSize: Metrics.textBody
                                            font.weight: Metrics.weightStrong
                                        }

                                        Text {
                                            width: parent.width
                                            height: Metrics.lineCaption * 2
                                            text: templateCard.modelData.desc
                                            textFormat: Text.PlainText
                                            wrapMode: Text.Wrap
                                            maximumLineCount: 2
                                            elide: Text.ElideRight
                                            color: Theme.muted
                                            font.family: Metrics.fontUi
                                            font.pixelSize: Metrics.textCaption
                                            font.weight: Metrics.weightBody
                                            lineHeight: Metrics.lineCaption
                                            lineHeightMode: Text.FixedHeight
                                        }
                                    }
                                }
                            }
                        }

                        Text {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            text: PlacementI18n.i18n("Double-click a template to skip ahead")
                            textFormat: Text.PlainText
                            color: Theme.muted
                            font.family: Metrics.fontUi
                            font.pixelSize: Metrics.textCaption
                            font.weight: Metrics.weightBody
                        }
                    }

                    // ── Step 1: Configure ────────────────────────────────────
                    Column {
                        objectName: "newLayoutStep1"
                        width: parent.width
                        visible: root.currentStep === 1
                        spacing: Metrics.gapLoose

                        // Monitor-proportioned preview frame.
                        Rectangle {
                            id: previewFrame

                            readonly property real _boxWidth: Math.min(parent.width, 320)
                            readonly property real _boxHeight: Math.max(96, Math.min(180, Math.round(_boxWidth / Math.max(1.0, root.screenAspectRatio))))

                            anchors.horizontalCenter: parent.horizontalCenter
                            width: _boxWidth
                            height: _boxHeight + Metrics.space24 + Metrics.space8
                            radius: Metrics.radiusCard
                            color: Theme.desktop
                            border.width: Metrics.lineWidth
                            border.color: Theme.line

                            Loader {
                                objectName: "newLayoutStep1PreviewLoader"
                                anchors.top: parent.top
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.bottom: templateBadge.top
                                anchors.margins: Metrics.space10
                                anchors.bottomMargin: Metrics.space6
                                active: dialogPopup.opened && root.currentStep === 1 && width >= 24 && height >= 24

                                sourceComponent: LayoutPreview {
                                    anchors.fill: parent
                                    windows: root._previewWindows(root.selectedTemplate.zones, true)
                                    gap: Metrics.space2
                                    windowColor: Theme.field
                                }
                            }

                            Chip {
                                id: templateBadge

                                anchors.horizontalCenter: parent.horizontalCenter
                                anchors.bottom: parent.bottom
                                anchors.bottomMargin: Metrics.space6
                                text: root.selectedTemplate.name
                                tone: "accent"
                            }
                        }

                        SettingGroup {
                            width: parent.width

                            Column {
                                width: parent.width
                                spacing: Metrics.space12

                                Column {
                                    width: parent.width
                                    spacing: Metrics.space6

                                    Text {
                                        width: parent.width
                                        text: PlacementI18n.i18n("Layout Name")
                                        textFormat: Text.PlainText
                                        color: Theme.muted
                                        font.family: Metrics.fontUi
                                        font.pixelSize: Metrics.textLabel
                                        font.weight: Metrics.weightStrong
                                    }

                                    Style.TextField {
                                        id: nameField

                                        objectName: "newLayoutNameField"
                                        width: parent.width
                                        placeholderText: PlacementI18n.i18n("My Layout")
                                        maximumLength: 40
                                        Accessible.name: PlacementI18n.i18n("Layout name")
                                        onTextEdited: root._errorText = ""
                                        Keys.onReturnPressed: event => {
                                            if (event.isAutoRepeat) {
                                                event.accepted = true;
                                                return;
                                            }
                                            event.accepted = true;
                                            if (dialogPopup.opened && !root._creating && nameField.text.trim().length > 0)
                                                root._submitCreate();
                                        }
                                        Keys.onEnterPressed: event => {
                                            if (event.isAutoRepeat) {
                                                event.accepted = true;
                                                return;
                                            }
                                            event.accepted = true;
                                            if (dialogPopup.opened && !root._creating && nameField.text.trim().length > 0)
                                                root._submitCreate();
                                        }
                                    }
                                }

                                Column {
                                    width: parent.width
                                    spacing: Metrics.space6

                                    Text {
                                        width: parent.width
                                        text: PlacementI18n.i18n("Aspect Ratio")
                                        textFormat: Text.PlainText
                                        color: Theme.muted
                                        font.family: Metrics.fontUi
                                        font.pixelSize: Metrics.textLabel
                                        font.weight: Metrics.weightStrong
                                    }

                                    Segmented {
                                        id: aspectSegmented

                                        objectName: "newLayoutAspectRatioSegmented"
                                        label: PlacementI18n.i18n("Aspect ratio")
                                        options: root._aspectRatioOptions
                                        onPicked: val => root.selectedAspectRatio = Number(val)

                                        Binding {
                                            target: aspectSegmented
                                            property: "value"
                                            value: Math.max(0, root.selectedAspectRatio)
                                            restoreMode: Binding.RestoreNone
                                        }
                                    }

                                    Text {
                                        width: parent.width
                                        visible: root.selectedAspectRatio <= 0
                                        text: PlacementI18n.i18n("This layout is offered on every monitor")
                                        textFormat: Text.PlainText
                                        wrapMode: Text.Wrap
                                        color: Theme.muted
                                        font.family: Metrics.fontUi
                                        font.pixelSize: Metrics.textCaption
                                        font.weight: Metrics.weightBody
                                    }
                                }

                                Rectangle {
                                    width: parent.width
                                    height: Metrics.lineWidth
                                    color: Theme.line
                                }

                                Style.CheckBox {
                                    id: openInEditorCheck

                                    objectName: "newLayoutOpenInEditorCheck"
                                    width: parent.width
                                    text: PlacementI18n.i18n("Open in editor after creation")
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

            InlineMessage {
                id: errorBanner

                objectName: "newLayoutErrorMessage"
                width: parent.width
                visible: root._errorText.length > 0
                kind: "error"
                text: root._errorText
            }
        }
    }
}
