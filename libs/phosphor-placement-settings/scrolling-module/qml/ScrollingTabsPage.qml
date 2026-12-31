// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style

// Scrolling > Tabs: Tab indicator style, position, sizing, colors, and font.
// Built directly on Phosphor.Design, Phosphor.Settings, and Phosphor.Style.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject _values: root.controller ? root.controller.values : null
    readonly property int _rev: root.controller ? root.controller.revision : 0
    readonly property var _consts: root.controller ? root.controller.constants : ({})
    readonly property Item _overlay: T.Overlay.overlay

    // Font picker dialog staging state
    property string _draftFamily: ""
    property int _draftWeight: 600
    property bool _draftItalic: false
    property bool _draftUnderline: false
    property bool _draftStrikeout: false
    property string _fontSearch: ""

    readonly property var _weightOptions: [
        {
            "value": 300,
            "text": qsTr("Light")
        },
        {
            "value": 400,
            "text": qsTr("Regular")
        },
        {
            "value": 500,
            "text": qsTr("Medium")
        },
        {
            "value": 600,
            "text": qsTr("SemiBold")
        },
        {
            "value": 700,
            "text": qsTr("Bold")
        },
        {
            "value": 800,
            "text": qsTr("ExtraBold")
        }
    ]

    readonly property var _filteredFamilies: {
        const all = root.controller ? root.controller.fontFamilies : [];
        const q = root._fontSearch.trim().toLowerCase();
        const out = [
            {
                "family": "",
                "label": qsTr("System font")
            }
        ];
        for (let i = 0; i < all.length; ++i) {
            const fam = String(all[i]);
            if (q.length === 0 || fam.toLowerCase().indexOf(q) >= 0) {
                out.push({
                    "family": fam,
                    "label": fam
                });
            }
        }
        return out;
    }

    readonly property bool _indicatorEnabled: {
        void root._rev;
        return root._values ? Boolean(root._values.tabIndicator) : true;
    }
    readonly property bool _hideWhenSingleTab: {
        void root._rev;
        return root._values ? Boolean(root._values.tabIndicatorHideWhenSingleTab) : false;
    }
    readonly property int _style: {
        void root._rev;
        return root._values ? Number(root._values.tabIndicatorStyle) : 1;
    }
    readonly property int _position: {
        void root._rev;
        return root._values ? Number(root._values.tabIndicatorPosition) : 0;
    }
    readonly property bool _placeWithinColumn: {
        void root._rev;
        return root._values ? Boolean(root._values.tabIndicatorPlaceWithinColumn) : false;
    }
    readonly property int _gap: {
        void root._rev;
        return root._values ? Number(root._values.tabIndicatorGap) : 2;
    }
    readonly property int _width: {
        void root._rev;
        return root._values ? Number(root._values.tabIndicatorWidth) : 4;
    }
    readonly property int _lengthPercent: {
        void root._rev;
        const prop = root._values ? Number(root._values.tabIndicatorLength) : 0.5;
        return Math.round(Math.max(0.05, Math.min(1.0, prop)) * 100);
    }
    readonly property int _gapsBetweenTabs: {
        void root._rev;
        return root._values ? Number(root._values.tabIndicatorGapsBetweenTabs) : 4;
    }
    readonly property int _cornerRadius: {
        void root._rev;
        return root._values ? Number(root._values.tabIndicatorCornerRadius) : 2;
    }
    readonly property string _activeColorRaw: {
        void root._rev;
        return root._values ? String(root._values.tabIndicatorActiveColor ?? "") : "";
    }
    readonly property string _inactiveColorRaw: {
        void root._rev;
        return root._values ? String(root._values.tabIndicatorInactiveColor ?? "") : "";
    }
    readonly property string _urgentColorRaw: {
        void root._rev;
        return root._values ? String(root._values.tabIndicatorUrgentColor ?? "") : "";
    }
    readonly property string _fontFamily: {
        void root._rev;
        return root._values ? String(root._values.tabIndicatorFontFamily ?? "") : "";
    }
    readonly property int _fontWeight: {
        void root._rev;
        return root._values ? Number(root._values.tabIndicatorFontWeight) : 600;
    }
    readonly property bool _fontItalic: {
        void root._rev;
        return root._values ? Boolean(root._values.tabIndicatorFontItalic) : false;
    }
    readonly property bool _fontUnderline: {
        void root._rev;
        return root._values ? Boolean(root._values.tabIndicatorFontUnderline) : false;
    }
    readonly property bool _fontStrikeout: {
        void root._rev;
        return root._values ? Boolean(root._values.tabIndicatorFontStrikeout) : false;
    }
    readonly property string _fontSummary: {
        void root._rev;
        return root.controller ? root.controller.fontSummary() : qsTr("System font");
    }
    readonly property bool _fontModified: {
        void root._rev;
        return root.controller ? root.controller.isFontModifiedFromDefault() : false;
    }

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _isModified(anchor: string): bool {
        void root._rev;
        return root.controller ? root.controller.isModifiedFromDefault(anchor) : false;
    }

    function _reset(anchor: string): void {
        if (root.controller)
            root.controller.resetAnchors([anchor]);
    }

    function _setValue(anchor: string, value: var): void {
        if (root._values)
            root._values[anchor] = value;
    }

    function _draftFamilyIndex(): int {
        const list = root._filteredFamilies;
        for (let i = 0; i < list.length; ++i) {
            if (list[i].family === root._draftFamily)
                return i;
        }
        return -1;
    }

    function _handleFontSearchConfirm(event: var): void {
        if (event.isAutoRepeat) {
            event.accepted = true;
            return;
        }
        if (root._fontSearch.trim().length > 0) {
            if (root._filteredFamilies.length > 1 && root._draftFamily !== root._filteredFamilies[1].family) {
                fontListView.currentIndex = 1;
                root._draftFamily = root._filteredFamilies[1].family;
                fontListView.positionViewAtIndex(1, ListView.Contain);
                event.accepted = true;
                return;
            }
            if (root._filteredFamilies.length <= 1) {
                event.accepted = true;
                return;
            }
        }
        event.accepted = false;
    }

    function _openFontDialog(): void {
        root._draftFamily = root._fontFamily;
        root._draftWeight = root._fontWeight;
        root._draftItalic = root._fontItalic;
        root._draftUnderline = root._fontUnderline;
        root._draftStrikeout = root._fontStrikeout;
        root._fontSearch = "";
        fontSearchField.clear();
        fontPickerPopup._focusReturn = root.Window.activeFocusItem ?? tabIndicatorFontBtn;
        fontPickerPopup.open();
    }

    SettingsFlickable {
        id: scroller

        anchors.fill: parent
        contentWidth: width
        naturalContentHeight: pageColumn.implicitHeight + 2 * Metrics.pageMargin

        Column {
            id: pageColumn

            x: scroller.centeredContentX
            y: Metrics.space8
            width: scroller.centeredContentWidth
            spacing: Metrics.gapSection

            // ── Tab indicator ────────────────────────────────────────────
            SettingSection {
                id: tabIndicatorSection

                objectName: "sectionTabIndicator"
                text: qsTr("Tab indicator")
                active: root._indicatorEnabled

                trailing: Style.Switch {
                    id: tabIndicatorSwitch

                    objectName: "tabIndicatorSwitch"
                    checked: root._indicatorEnabled
                    Accessible.name: qsTr("Show tab indicator")
                    onToggled: root._setValue("tabIndicator", checked)
                }

                Component.onCompleted: scroller.registerSearchAnchor("tabIndicator", tabIndicatorSection)
                Component.onDestruction: scroller.unregisterSearchAnchor("tabIndicator", tabIndicatorSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: includeSingleRow

                        objectName: "rowTabIndicatorHideWhenSingleTab"
                        text: qsTr("Include single-window columns")
                        modified: root._isModified("tabIndicatorHideWhenSingleTab")
                        onReset: root._reset("tabIndicatorHideWhenSingleTab")

                        Component.onCompleted: scroller.registerSearchAnchor("tabIndicatorHideWhenSingleTab", includeSingleRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("tabIndicatorHideWhenSingleTab", includeSingleRow)

                        Style.Switch {
                            objectName: "includeSingleWindowSwitch"
                            checked: !root._hideWhenSingleTab
                            Accessible.name: qsTr("Include single-window columns")
                            onToggled: root._setValue("tabIndicatorHideWhenSingleTab", !checked)
                        }
                    }

                    SettingRow {
                        id: styleRow

                        objectName: "rowTabIndicatorStyle"
                        text: qsTr("Style")
                        modified: root._isModified("tabIndicatorStyle")
                        onReset: root._reset("tabIndicatorStyle")

                        Component.onCompleted: scroller.registerSearchAnchor("tabIndicatorStyle", styleRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("tabIndicatorStyle", styleRow)

                        Segmented {
                            id: styleSegmented

                            objectName: "tabIndicatorStyleSegmented"
                            label: qsTr("Style")
                            options: [
                                {
                                    "value": Number(root._consts.styleNames ?? 0),
                                    "text": qsTr("Names")
                                },
                                {
                                    "value": Number(root._consts.styleLine ?? 1),
                                    "text": qsTr("Line")
                                }
                            ]
                            onPicked: value => root._setValue("tabIndicatorStyle", value)

                            Binding {
                                target: styleSegmented
                                property: "value"
                                value: root._style
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: positionRow

                        objectName: "rowTabIndicatorPosition"
                        text: qsTr("Position")
                        modified: root._isModified("tabIndicatorPosition")
                        onReset: root._reset("tabIndicatorPosition")

                        Component.onCompleted: scroller.registerSearchAnchor("tabIndicatorPosition", positionRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("tabIndicatorPosition", positionRow)

                        Segmented {
                            id: positionSegmented

                            objectName: "tabIndicatorPositionSegmented"
                            label: qsTr("Position")
                            options: [
                                {
                                    "value": Number(root._consts.positionLeft ?? 0),
                                    "text": qsTr("Left")
                                },
                                {
                                    "value": Number(root._consts.positionRight ?? 1),
                                    "text": qsTr("Right")
                                },
                                {
                                    "value": Number(root._consts.positionTop ?? 2),
                                    "text": qsTr("Top")
                                },
                                {
                                    "value": Number(root._consts.positionBottom ?? 3),
                                    "text": qsTr("Bottom")
                                }
                            ]
                            onPicked: value => root._setValue("tabIndicatorPosition", value)

                            Binding {
                                target: positionSegmented
                                property: "value"
                                value: root._position
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: placeWithinRow

                        objectName: "rowTabIndicatorPlaceWithinColumn"
                        text: qsTr("Reserve space inside column")
                        modified: root._isModified("tabIndicatorPlaceWithinColumn")
                        onReset: root._reset("tabIndicatorPlaceWithinColumn")

                        Component.onCompleted: scroller.registerSearchAnchor("tabIndicatorPlaceWithinColumn", placeWithinRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("tabIndicatorPlaceWithinColumn", placeWithinRow)

                        Style.Switch {
                            objectName: "placeWithinColumnSwitch"
                            checked: root._placeWithinColumn
                            Accessible.name: qsTr("Reserve space inside column")
                            onToggled: root._setValue("tabIndicatorPlaceWithinColumn", checked)
                        }
                    }
                }
            }

            // ── Size ─────────────────────────────────────────────────────
            SettingSection {
                id: sizingSection

                objectName: "sectionTabIndicatorSizing"
                text: qsTr("Size")
                active: root._indicatorEnabled

                Component.onCompleted: scroller.registerSearchAnchor("tabIndicatorSizing", sizingSection)
                Component.onDestruction: scroller.unregisterSearchAnchor("tabIndicatorSizing", sizingSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: gapRow

                        objectName: "rowTabIndicatorGap"
                        text: qsTr("Gap to window")
                        modified: root._isModified("tabIndicatorGap")
                        onReset: root._reset("tabIndicatorGap")

                        Component.onCompleted: scroller.registerSearchAnchor("tabIndicatorGap", gapRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("tabIndicatorGap", gapRow)

                        Style.Slider {
                            id: gapSlider

                            objectName: "tabIndicatorGapSlider"
                            from: Number(root._consts.gapMin ?? -64)
                            to: Number(root._consts.gapMax ?? 64)
                            stepSize: 1
                            decimals: 0
                            suffix: qsTr("px")
                            Accessible.name: qsTr("Gap to window")
                            onMoved: root._setValue("tabIndicatorGap", Math.round(value))

                            Binding {
                                target: gapSlider
                                property: "value"
                                value: root._gap
                                when: !gapSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: widthRow

                        objectName: "rowTabIndicatorWidth"
                        text: qsTr("Thickness")
                        modified: root._isModified("tabIndicatorWidth")
                        onReset: root._reset("tabIndicatorWidth")

                        Component.onCompleted: scroller.registerSearchAnchor("tabIndicatorWidth", widthRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("tabIndicatorWidth", widthRow)

                        Style.Slider {
                            id: widthSlider

                            objectName: "tabIndicatorWidthSlider"
                            from: Number(root._consts.widthMin ?? 1)
                            to: Number(root._consts.widthMax ?? 64)
                            stepSize: 1
                            decimals: 0
                            suffix: qsTr("px")
                            Accessible.name: qsTr("Thickness")
                            onMoved: root._setValue("tabIndicatorWidth", Math.round(value))

                            Binding {
                                target: widthSlider
                                property: "value"
                                value: root._width
                                when: !widthSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: lengthRow

                        objectName: "rowTabIndicatorLength"
                        text: qsTr("Length")
                        modified: root._isModified("tabIndicatorLength")
                        onReset: root._reset("tabIndicatorLength")

                        Component.onCompleted: scroller.registerSearchAnchor("tabIndicatorLength", lengthRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("tabIndicatorLength", lengthRow)

                        Style.Slider {
                            id: lengthSlider

                            objectName: "tabIndicatorLengthSlider"
                            from: Number(root._consts.lengthMinPercent ?? 5)
                            to: Number(root._consts.lengthMaxPercent ?? 100)
                            stepSize: 5
                            decimals: 0
                            suffix: qsTr("%")
                            Accessible.name: qsTr("Length")
                            onMoved: root._setValue("tabIndicatorLength", Math.round(value) / 100.0)

                            Binding {
                                target: lengthSlider
                                property: "value"
                                value: root._lengthPercent
                                when: !lengthSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: gapsBetweenRow

                        objectName: "rowTabIndicatorGapsBetweenTabs"
                        text: qsTr("Gap between tabs")
                        modified: root._isModified("tabIndicatorGapsBetweenTabs")
                        onReset: root._reset("tabIndicatorGapsBetweenTabs")

                        Component.onCompleted: scroller.registerSearchAnchor("tabIndicatorGapsBetweenTabs", gapsBetweenRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("tabIndicatorGapsBetweenTabs", gapsBetweenRow)

                        Style.Slider {
                            id: gapsBetweenSlider

                            objectName: "tabIndicatorGapsBetweenTabsSlider"
                            from: Number(root._consts.gapsBetweenMin ?? 0)
                            to: Number(root._consts.gapsBetweenMax ?? 64)
                            stepSize: 1
                            decimals: 0
                            suffix: qsTr("px")
                            Accessible.name: qsTr("Gap between tabs")
                            onMoved: root._setValue("tabIndicatorGapsBetweenTabs", Math.round(value))

                            Binding {
                                target: gapsBetweenSlider
                                property: "value"
                                value: root._gapsBetweenTabs
                                when: !gapsBetweenSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: cornerRadiusRow

                        objectName: "rowTabIndicatorCornerRadius"
                        text: qsTr("Corner radius")
                        modified: root._isModified("tabIndicatorCornerRadius")
                        onReset: root._reset("tabIndicatorCornerRadius")

                        Component.onCompleted: scroller.registerSearchAnchor("tabIndicatorCornerRadius", cornerRadiusRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("tabIndicatorCornerRadius", cornerRadiusRow)

                        Style.Slider {
                            id: cornerRadiusSlider

                            objectName: "tabIndicatorCornerRadiusSlider"
                            from: Number(root._consts.cornerRadiusPill ?? -1)
                            to: Number(root._consts.cornerRadiusMax ?? 64)
                            stepSize: 1
                            decimals: 0
                            format: v => Math.round(v) < 0 ? qsTr("Round") : qsTr("%1 px").arg(Math.round(v))
                            Accessible.name: qsTr("Corner radius")
                            onMoved: root._setValue("tabIndicatorCornerRadius", Math.round(value))

                            Binding {
                                target: cornerRadiusSlider
                                property: "value"
                                value: root._cornerRadius
                                when: !cornerRadiusSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Colors and font ──────────────────────────────────────────
            SettingSection {
                id: colorsSection

                objectName: "sectionTabIndicatorColors"
                text: qsTr("Colors and font")
                active: root._indicatorEnabled

                Component.onCompleted: scroller.registerSearchAnchor("tabIndicatorColors", colorsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor("tabIndicatorColors", colorsSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: activeColorRow

                        objectName: "rowTabIndicatorActiveColor"
                        text: qsTr("Active tab")
                        modified: root._isModified("tabIndicatorActiveColor")
                        onReset: root._reset("tabIndicatorActiveColor")

                        Component.onCompleted: scroller.registerSearchAnchor("tabIndicatorActiveColor", activeColorRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("tabIndicatorActiveColor", activeColorRow)

                        ColorButton {
                            id: activeColorButton

                            objectName: "tabIndicatorActiveColorButton"
                            text: qsTr("Active tab")
                            alpha: true
                            onEdited: root._setValue("tabIndicatorActiveColor", color.toString())

                            Binding {
                                target: activeColorButton
                                property: "color"
                                value: root._activeColorRaw !== "" ? root._activeColorRaw : Theme.accent
                                when: !activeColorButton.open
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: inactiveColorRow

                        objectName: "rowTabIndicatorInactiveColor"
                        text: qsTr("Inactive tab")
                        modified: root._isModified("tabIndicatorInactiveColor")
                        onReset: root._reset("tabIndicatorInactiveColor")

                        Component.onCompleted: scroller.registerSearchAnchor("tabIndicatorInactiveColor", inactiveColorRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("tabIndicatorInactiveColor", inactiveColorRow)

                        ColorButton {
                            id: inactiveColorButton

                            objectName: "tabIndicatorInactiveColorButton"
                            text: qsTr("Inactive tab")
                            alpha: true
                            onEdited: root._setValue("tabIndicatorInactiveColor", color.toString())

                            Binding {
                                target: inactiveColorButton
                                property: "color"
                                value: root._inactiveColorRaw !== "" ? root._inactiveColorRaw : Theme.muted
                                when: !inactiveColorButton.open
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: urgentColorRow

                        objectName: "rowTabIndicatorUrgentColor"
                        text: qsTr("Urgent tab")
                        modified: root._isModified("tabIndicatorUrgentColor")
                        onReset: root._reset("tabIndicatorUrgentColor")

                        Component.onCompleted: scroller.registerSearchAnchor("tabIndicatorUrgentColor", urgentColorRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("tabIndicatorUrgentColor", urgentColorRow)

                        ColorButton {
                            id: urgentColorButton

                            objectName: "tabIndicatorUrgentColorButton"
                            text: qsTr("Urgent tab")
                            alpha: true
                            onEdited: root._setValue("tabIndicatorUrgentColor", color.toString())

                            Binding {
                                target: urgentColorButton
                                property: "color"
                                value: root._urgentColorRaw !== "" ? root._urgentColorRaw : Theme.danger
                                when: !urgentColorButton.open
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: fontRow

                        objectName: "rowTabIndicatorFont"
                        text: qsTr("Tab font")
                        modified: root._fontModified
                        onReset: {
                            if (root.controller)
                                root.controller.resetFont();
                        }

                        Component.onCompleted: scroller.registerSearchAnchor("tabIndicatorFont", fontRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("tabIndicatorFont", fontRow)

                        Style.Button {
                            id: tabIndicatorFontBtn

                            objectName: "tabIndicatorFontButton"
                            text: root._fontSummary
                            font.family: root._fontFamily !== "" ? root._fontFamily : (root.controller ? root.controller.defaultFontFamily : Metrics.fontUi)
                            font.weight: root._fontWeight
                            font.italic: root._fontItalic
                            font.underline: root._fontUnderline
                            font.strikeout: root._fontStrikeout
                            Accessible.name: qsTr("Tab font, %1").arg(root._fontSummary)
                            onClicked: root._openFontDialog()
                        }
                    }
                }
            }
        }
    }

    // ── Font picker modal dialog ─────────────────────────────────────────
    T.Popup {
        id: fontPickerPopup

        property Item _focusReturn: null

        objectName: "tabFontPickerPopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: root._overlay ?? root
        anchors.centerIn: parent
        width: {
            const host = root._overlay ?? parent;
            return Math.min(440, host && host.width > 0 ? Math.max(300, host.width - 2 * Metrics.pageMargin) : 440);
        }
        height: {
            const host = root._overlay ?? parent;
            return Math.min(fontPickerCard.implicitHeight, host && host.height > 0 ? Math.max(260, host.height - 2 * Metrics.pageMargin) : fontPickerCard.implicitHeight);
        }

        onOpened: {
            fontSearchField.forceActiveFocus();
            const idx = root._draftFamilyIndex();
            if (idx >= 0) {
                fontListView.currentIndex = idx;
                fontListView.positionViewAtIndex(idx, ListView.Center);
            }
        }
        onClosed: {
            const target = (fontPickerPopup._focusReturn && fontPickerPopup._focusReturn.visible && fontPickerPopup._focusReturn.enabled) ? fontPickerPopup._focusReturn : tabIndicatorFontBtn;
            fontPickerPopup._focusReturn = null;
            if (target && target.visible && target.enabled)
                target.forceActiveFocus();
        }

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: fontPickerCard

            width: fontPickerPopup.width
            title: qsTr("Tab font")
            text: qsTr("Choose a typeface and style for tab labels.")
            acceptText: qsTr("Apply")
            rejectText: qsTr("Cancel")
            onAccepted: {
                if (!fontPickerPopup.opened || !root._values)
                    return;
                root._setValue("tabIndicatorFontFamily", root._draftFamily);
                root._setValue("tabIndicatorFontWeight", root._draftWeight);
                root._setValue("tabIndicatorFontItalic", root._draftItalic);
                root._setValue("tabIndicatorFontUnderline", root._draftUnderline);
                root._setValue("tabIndicatorFontStrikeout", root._draftStrikeout);
                fontPickerPopup.close();
            }
            onRejected: fontPickerPopup.close()

            SearchField {
                id: fontSearchField

                objectName: "fontSearchField"
                width: parent.width
                placeholderText: qsTr("Search fonts")
                onTextChanged: root._fontSearch = text
                Keys.onDownPressed: event => {
                    if (fontListView.count > 0) {
                        const targetIdx = root._fontSearch.trim().length > 0 && fontListView.count > 1 ? 1 : Math.max(0, root._draftFamilyIndex());
                        fontListView.currentIndex = targetIdx;
                        root._draftFamily = root._filteredFamilies[targetIdx].family;
                        fontListView.positionViewAtIndex(targetIdx, ListView.Contain);
                        fontListView.forceActiveFocus();
                        event.accepted = true;
                    }
                }
                Keys.onReturnPressed: event => root._handleFontSearchConfirm(event)
                Keys.onEnterPressed: event => root._handleFontSearchConfirm(event)
            }

            Rectangle {
                id: fontListFrame

                width: parent.width
                height: 150
                radius: Metrics.radiusInner
                color: Theme.field
                border.width: Metrics.lineWidth
                border.color: Theme.line

                FocusRing {
                    target: fontListFrame
                    around: fontListFrame.radius
                    visible: fontListView.activeFocus
                }

                ListView {
                    id: fontListView

                    objectName: "fontFamilyListView"
                    anchors.fill: parent
                    anchors.margins: Metrics.space4
                    model: root._filteredFamilies
                    clip: true
                    activeFocusOnTab: true
                    boundsBehavior: Flickable.StopAtBounds

                    Accessible.role: Accessible.List
                    Accessible.name: qsTr("Font family")

                    T.ScrollIndicator.vertical: Style.ScrollIndicator {}

                    Keys.onUpPressed: event => {
                        if (count <= 0)
                            return;
                        const cur = root._draftFamilyIndex();
                        const next = cur > 0 ? cur - 1 : 0;
                        currentIndex = next;
                        root._draftFamily = root._filteredFamilies[next].family;
                        positionViewAtIndex(next, ListView.Contain);
                        event.accepted = true;
                    }
                    Keys.onDownPressed: event => {
                        if (count <= 0)
                            return;
                        const cur = root._draftFamilyIndex();
                        const next = cur >= 0 ? Math.min(count - 1, cur + 1) : 0;
                        currentIndex = next;
                        root._draftFamily = root._filteredFamilies[next].family;
                        positionViewAtIndex(next, ListView.Contain);
                        event.accepted = true;
                    }
                    Keys.onPressed: event => {
                        if (count <= 0)
                            return;
                        if (event.key === Qt.Key_Home) {
                            currentIndex = 0;
                            root._draftFamily = root._filteredFamilies[0].family;
                            positionViewAtIndex(0, ListView.Contain);
                            event.accepted = true;
                        } else if (event.key === Qt.Key_End) {
                            const last = count - 1;
                            currentIndex = last;
                            root._draftFamily = root._filteredFamilies[last].family;
                            positionViewAtIndex(last, ListView.Contain);
                            event.accepted = true;
                        }
                    }

                    delegate: Rectangle {
                        id: fontItem

                        required property int index
                        required property var modelData
                        readonly property bool selected: root._draftFamily === modelData.family

                        width: ListView.view ? ListView.view.width : 0
                        height: Metrics.controlHeight
                        radius: Metrics.radiusInner
                        color: selected ? Theme.tint(Theme.accent, 0.22) : fontHover.hovered ? Theme.hover : "transparent"

                        Accessible.role: Accessible.ListItem
                        Accessible.name: fontItem.modelData.label
                        Accessible.selected: fontItem.selected

                        HoverHandler {
                            id: fontHover
                        }

                        MouseArea {
                            anchors.fill: parent
                            onClicked: {
                                fontListView.currentIndex = fontItem.index;
                                root._draftFamily = fontItem.modelData.family;
                                fontListView.forceActiveFocus();
                            }
                        }

                        Text {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.leftMargin: Metrics.space8
                            anchors.rightMargin: Metrics.space8
                            anchors.verticalCenter: parent.verticalCenter
                            text: fontItem.modelData.label
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            color: Theme.text
                            font.family: fontItem.modelData.family !== "" ? fontItem.modelData.family : (root.controller ? root.controller.defaultFontFamily : Metrics.fontUi)
                            font.pixelSize: Metrics.textBody
                            font.weight: fontItem.selected ? Metrics.weightStrong : Metrics.weightBody
                        }
                    }
                }
            }

            Row {
                width: parent.width
                spacing: Metrics.space8

                Style.Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Weight")
                    color: Theme.muted
                }

                Style.ComboBox {
                    id: weightCombo

                    implicitWidth: 140
                    model: root._weightOptions.map(w => w.text)
                    Accessible.name: qsTr("Font weight")
                    onActivated: index => {
                        if (index >= 0 && index < root._weightOptions.length)
                            root._draftWeight = root._weightOptions[index].value;
                    }

                    Binding {
                        target: weightCombo
                        property: "currentIndex"
                        value: Math.max(0, root._weightOptions.findIndex(w => w.value === root._draftWeight))
                        when: !weightCombo.popup.visible
                        restoreMode: Binding.RestoreNone
                    }
                }
            }

            Row {
                width: parent.width
                spacing: Metrics.space12

                Style.CheckBox {
                    text: qsTr("Italic")
                    checked: root._draftItalic
                    onToggled: root._draftItalic = checked
                }

                Style.CheckBox {
                    text: qsTr("Underline")
                    checked: root._draftUnderline
                    onToggled: root._draftUnderline = checked
                }

                Style.CheckBox {
                    text: qsTr("Strikeout")
                    checked: root._draftStrikeout
                    onToggled: root._draftStrikeout = checked
                }
            }

            Rectangle {
                width: parent.width
                height: 44
                radius: Metrics.radiusInner
                color: Theme.desktop

                Text {
                    anchors.centerIn: parent
                    text: qsTr("Active tab label")
                    textFormat: Text.PlainText
                    color: Theme.text
                    font.family: root._draftFamily !== "" ? root._draftFamily : (root.controller ? root.controller.defaultFontFamily : Metrics.fontUi)
                    font.pixelSize: Metrics.textRow
                    font.weight: root._draftWeight
                    font.italic: root._draftItalic
                    font.underline: root._draftUnderline
                    font.strikeout: root._draftStrikeout
                }
            }
        }
    }
}
