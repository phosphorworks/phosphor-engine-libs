// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Layouts
import "../../js/WizardUtils.js" as WizardUtils
import org.kde.kirigami as Kirigami
import Phosphor.Components as Components
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief Multi-step wizard for creating a new snapping layout.
 *
 * Step 1: Choose a template (visual grid of zone previews)
 * Step 2: Configure name, aspect ratio, and options
 */
Kirigami.Dialog {
    id: root

    /// The LayoutLibrary part of the page: createLayout and the failure signal.
    required property QtObject library
    property int currentStep: 0
    property string selectedType: "custom"
    property int selectedAspectRatio: -1
    property bool openInEditor: true
    property string _previousAutoName: ""
    // Set for the duration of a create, so the button and the Return key
    // cannot both land a second createNewLayout call.
    property bool _creating: false
    // Match the monitor's aspect ratio for the preview, clamped to [1.0, 3.6]
    // so an extreme ratio (e.g. 32:9) keeps the preview usable.
    // Read through the content Item rather than this root. `Screen` on a Popup
    // resolves against no window of its own, so it answers for the primary
    // monitor: the preview took the primary display's ratio even when the
    // dialog was open on another one. Through the Item it follows the window,
    // and as a binding it keeps following it across screens rather than
    // sampling once on open.
    readonly property real screenAspectRatio: WizardUtils.clampedScreenAspectRatio(dialogContent.Screen.width, dialogContent.Screen.height)
    // Template previews match TemplateService strategies exactly
    // (see editor/src/services/TemplateService.cpp and core/types/constants.h)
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
    // Resolve the selected template's data for step 2 preview
    readonly property var selectedTemplate: {
        for (let i = 0; i < templates.length; i++) {
            if (templates[i].type === root.selectedType)
                return templates[i];
        }
        return templates[0];
    }

    function selectTemplate(templateData) {
        root.selectedType = templateData.type;
        if (nameField.text === "" || nameField.text === root._previousAutoName) {
            let autoName = PlacementI18n.i18n("My %1 Layout", templateData.name);
            nameField.text = autoName;
            root._previousAutoName = autoName;
        }
    }

    title: PlacementI18n.i18nc("@title:window", "New Layout")
    preferredWidth: Math.min(Kirigami.Units.gridUnit * 40, parent ? parent.width * 0.9 : Kirigami.Units.gridUnit * 40)
    standardButtons: Kirigami.Dialog.NoButton
    padding: Kirigami.Units.largeSpacing
    onOpened: {
        root.currentStep = 0;
        root.selectedType = "custom";
        root.selectedAspectRatio = -1;
        root.openInEditor = true;
        nameField.text = "";
        root._previousAutoName = "";
        root._creating = false;
        wizardFooter.errorText = "";
    }
    onClosed: {
        root._creating = false;
    }

    ColumnLayout {
        id: dialogContent

        enabled: !root._creating
        spacing: Kirigami.Units.largeSpacing

        // ── Step indicator ─────────────────────────────────────────────
        WizardStepIndicator {
            stepLabels: [PlacementI18n.i18n("Template"), PlacementI18n.i18n("Configure")]
            currentStep: root.currentStep
        }

        Kirigami.Separator {
            Layout.fillWidth: true
        }

        // ── Page stack ─────────────────────────────────────────────────
        StackLayout {
            Layout.fillWidth: true
            currentIndex: root.currentStep

            // ── Step 1: Template picker ────────────────────────────────
            ColumnLayout {
                spacing: Kirigami.Units.largeSpacing

                Label {
                    text: PlacementI18n.i18n("Choose a starting point")
                    font.weight: Font.DemiBold
                    Layout.alignment: Qt.AlignHCenter
                    opacity: 0.7
                }

                GridLayout {
                    Layout.fillWidth: true
                    columns: 3
                    columnSpacing: Kirigami.Units.mediumSpacing
                    rowSpacing: Kirigami.Units.mediumSpacing

                    Repeater {
                        model: root.templates

                        delegate: WizardTemplateCard {
                            id: templateDelegate

                            required property var modelData

                            templateName: templateDelegate.modelData.name
                            templateDesc: templateDelegate.modelData.desc
                            selected: root.selectedType === templateDelegate.modelData.type
                            onClicked: root.selectTemplate(templateDelegate.modelData)
                            onDoubleClicked: {
                                root.selectTemplate(templateDelegate.modelData);
                                root.currentStep = 1;
                            }

                            Components.ZonePreview {
                                anchors.fill: parent
                                zones: templateDelegate.modelData.zones
                                showZoneNumbers: true
                                isHovered: templateDelegate.isHovered || templateDelegate.selected
                                highlightColor: Kirigami.Theme.highlightColor
                                activeOpacity: templateDelegate.selected ? 0.6 : 0.45
                            }
                        }
                    }
                }

                Label {
                    Layout.alignment: Qt.AlignHCenter
                    text: PlacementI18n.i18n("Double-click a template to skip ahead")
                    font.pointSize: SmallText.pointSize
                    opacity: 0.4
                }
            }

            // ── Step 2: Configure ──────────────────────────────────────
            ColumnLayout {
                spacing: Kirigami.Units.largeSpacing

                // Landscape preview matching monitor aspect ratio
                WizardPreviewFrame {
                    aspectRatio: root.screenAspectRatio

                    Components.ZonePreview {
                        anchors.fill: parent
                        anchors.margins: Kirigami.Units.largeSpacing
                        // Space for the bottom name bar (LayoutThumbnail's
                        // wrapper reserves 3 gridUnits of `_verticalChrome`
                        // instead; this frame only needs to clear the badge).
                        anchors.bottomMargin: Kirigami.Units.gridUnit * 1.5 + Kirigami.Units.smallSpacing
                        zones: root.selectedTemplate.zones
                        showZoneNumbers: true
                        isHovered: true
                        highlightColor: Kirigami.Theme.highlightColor
                        activeOpacity: 0.7
                    }

                    WizardPreviewBadge {
                        text: root.selectedTemplate.name
                    }
                }

                // Config card
                WizardConfigCard {
                    // Name
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.smallSpacing

                        Label {
                            text: PlacementI18n.i18n("Layout Name")
                            font.weight: Font.DemiBold
                            opacity: 0.7
                        }

                        TextField {
                            id: nameField

                            Layout.fillWidth: true
                            placeholderText: PlacementI18n.i18n("My Layout")
                            // The maximum length of a layout name, the same
                            // cap as the layout name field of the editor.
                            maximumLength: 40
                            Accessible.name: PlacementI18n.i18n("Layout name")
                            // Return creates the layout while the name field holds
                            // focus, the way a dialog's default button would. Scoped
                            // to this field rather than a footer-wide Shortcut: a
                            // Shortcut preempts the focused item, so it would steal
                            // Return from the aspect-ratio group's own selection
                            // handler, and it would stay armed after the dialog
                            // closed. Same contract as NewAlgorithmDialog.
                            //
                            // A failed create releases the `_creating` guard so the
                            // user can retry, which leaves a held Return free to
                            // re-fire the IPC call on every repeat. Ignore
                            // auto-repeat so one press is one attempt.
                            Keys.onReturnPressed: event => {
                                if (!event.isAutoRepeat && wizardFooter.createEnabled)
                                    wizardFooter.createClicked();
                            }
                            Keys.onEnterPressed: event => {
                                if (!event.isAutoRepeat && wizardFooter.createEnabled)
                                    wizardFooter.createClicked();
                            }
                        }

                        Connections {
                            function onCurrentStepChanged() {
                                if (root.currentStep === 1)
                                    nameField.forceActiveFocus();
                            }

                            target: root
                        }
                    }

                    // Aspect ratio
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.smallSpacing

                        Label {
                            text: PlacementI18n.i18n("Aspect Ratio")
                            font.weight: Font.DemiBold
                            opacity: 0.7
                        }

                        // Index maps straight onto AspectRatioClass
                        // (Any=0, Standard=1, Ultrawide=2, SuperUltrawide=3,
                        // Portrait=4), the same way the editor's
                        // LayoutSettingsDialog and the layout filter do. The
                        // value travels unmapped into setLayoutAspectRatioClass,
                        // so a shift here would tag every layout with the
                        // neighboring class and put Portrait out of reach.
                        //
                        // selectedAspectRatio starts at -1 for "not chosen",
                        // which createNewLayout reads as "skip the call" and
                        // leaves the daemon's own Any default. From that
                        // initial state, clicking Any is swallowed rather than
                        // writing 0: the group already displays index 0 (the
                        // Math.max below clamps -1 to 0), so its same-index
                        // click guard eats the click and selectedAspectRatio
                        // stays -1. Once another class has been picked the
                        // index no longer matches, so clicking Any does write
                        // 0. The daemon default is Any, so the net behavior is
                        // the same either way.
                        SettingsButtonGroup {
                            Accessible.name: PlacementI18n.i18n("Aspect ratio")
                            model: [PlacementI18n.i18n("Any"), "16:9", "21:9", "32:9", PlacementI18n.i18n("Portrait")]
                            currentIndex: Math.max(0, root.selectedAspectRatio)
                            onIndexChanged: index => {
                                root.selectedAspectRatio = index;
                            }
                        }

                        Label {
                            visible: root.selectedAspectRatio <= 0
                            text: PlacementI18n.i18n("This layout is offered on every monitor")
                            font.pointSize: SmallText.pointSize
                            opacity: 0.4
                        }
                    }

                    Kirigami.Separator {
                        Layout.fillWidth: true
                    }

                    // Options
                    CheckBox {
                        // AbstractButton already names itself from `text`.
                        text: PlacementI18n.i18n("Open in editor after creation")
                        checked: root.openInEditor
                        onToggled: root.openInEditor = checked
                    }
                }
            }
        }
    }

    Connections {
        function onLayoutCreateFinished(ok, error) {
            if (!root._creating)
                return;
            if (ok) {
                root.close();
            } else {
                root._creating = false;
                if (root.opened)
                    wizardFooter.errorText = error.length > 0 ? error : PlacementI18n.i18n("Could not create the layout.");
            }
        }

        target: root.library
    }

    footer: WizardFooter {
        id: wizardFooter

        currentStep: root.currentStep
        createText: PlacementI18n.i18n("Create Layout")
        createEnabled: nameField.text.trim().length > 0 && !root._creating
        busy: root._creating
        onBackClicked: root.currentStep = 0
        onNextClicked: root.currentStep = 1
        onCreateClicked: {
            // close() runs an exit transition during which the footer stays
            // live, so without this a second click would create a second
            // layout. Return key auto-repeat reaches the same handler.
            if (root._creating)
                return;

            root._creating = true;
            wizardFooter.errorText = "";
            root.library.createLayout(nameField.text.trim(), root.selectedType, root.selectedAspectRatio, root.openInEditor);
        }
        onCancelClicked: root.close()
    }
}
