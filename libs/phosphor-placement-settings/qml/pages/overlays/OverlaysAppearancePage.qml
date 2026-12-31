// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Appearance → Overlays → Appearance. How the drag-time zone overlay looks:
// zone colors, opacity, borders, labels, and overlay effects.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject _values: root.controller ? root.controller.values : null
    readonly property QtObject _fonts: root.controller && root.controller.parts ? root.controller.parts.fonts : null
    readonly property Item _overlay: T.Overlay.overlay

    property int _rev: 0
    property bool _syncingSpinBoxes: false

    // The five settings of the Font row.
    readonly property var _fontAnchors: ["labelFontFamily", "labelFontWeight", "labelFontItalic", "labelFontUnderline", "labelFontStrikeout"]
    readonly property bool _fontIsDefault: {
        void root._rev;
        if (!root.controller || !root._values)
            return true;
        return root._fontAnchors.every(anchor => root._values[anchor] === root.controller.meta(anchor).defaultValue);
    }

    // Font picker modal working state.
    property string _draftChoice: ""
    property string _draftFamily: ""
    property string _draftStyle: ""
    property int _draftWeight: Font.DemiBold
    property bool _draftItalic: false
    property bool _draftUnderline: false
    property bool _draftStrikeout: false
    property int _requestedWeight: Font.DemiBold
    property bool _requestedItalic: false
    property var _allFontFamilies: []
    property string _fontSearch: ""
    property var _availableStyles: []

    readonly property string _defaultFontFamily: Metrics.fontMono

    readonly property var _visibleFamilies: {
        const rows = [""].concat(root._allFontFamilies);
        const q = root._fontSearch.trim().toLowerCase();
        if (q.length === 0)
            return rows;
        return rows.filter(f => root._familyLabel(f).toLowerCase().indexOf(q) !== -1);
    }

    readonly property string _fontFamily: root._stringValue("labelFontFamily")
    readonly property int _fontWeight: root._intValue("labelFontWeight", Font.DemiBold)
    readonly property bool _fontItalic: root._boolValue("labelFontItalic")
    readonly property bool _fontUnderline: root._boolValue("labelFontUnderline")
    readonly property bool _fontStrikeout: root._boolValue("labelFontStrikeout")

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _meta(anchor: string): var {
        return root.controller ? root.controller.meta(anchor) : ({});
    }

    function _boolValue(anchor: string): bool {
        void root._rev;
        return root._values ? Boolean(root._values[anchor]) : false;
    }

    function _intValue(anchor: string, fallback: int): int {
        void root._rev;
        if (!root._values || root._values[anchor] === undefined)
            return fallback !== undefined ? fallback : 0;
        const n = Number(root._values[anchor]);
        return isFinite(n) ? Math.round(n) : (fallback !== undefined ? fallback : 0);
    }

    function _stringValue(anchor: string): string {
        void root._rev;
        return root._values ? String(root._values[anchor] ?? "") : "";
    }

    function _percentValue(anchor: string): int {
        void root._rev;
        if (!root._values)
            return 0;
        const n = Number(root._values[anchor] ?? 0);
        return isFinite(n) ? Math.round(n * 100) : 0;
    }

    function _isModified(anchor: string): bool {
        void root._rev;
        if (!root.controller || !root._values)
            return false;
        const meta = root.controller.meta(anchor);
        if (!meta || meta.defaultValue === undefined)
            return false;
        const current = root._values[anchor];
        const def = meta.defaultValue;
        if (typeof def === "boolean")
            return Boolean(current) !== def;
        if (typeof def === "number")
            return Math.abs(Number(current) - def) > 0.0001;
        return String(current ?? "") !== String(def ?? "");
    }

    function _setValue(anchor: string, value: var): void {
        if (root._values)
            root._values[anchor] = value;
    }

    function _reset(anchor: string): void {
        if (root.controller)
            root.controller.resetAnchors([anchor]);
    }

    function _toHexArgb(c: color, opaque: bool): string {
        function pad(v: real): string {
            return Math.max(0, Math.min(255, Math.round(v * 255))).toString(16).padStart(2, "0");
        }
        const a = opaque ? "FF" : pad(c.a);
        return ("#" + a + pad(c.r) + pad(c.g) + pad(c.b)).toUpperCase();
    }

    function _parseIntSpin(text: string, locale: var, fallback: int, minVal: int, maxVal: int): int {
        const trimmed = text.trim();
        if (trimmed === "")
            return fallback;
        const unit = PlacementI18n.i18nc("pixel unit", "px").toLowerCase();
        const cleaned = trimmed.toLowerCase().endsWith(unit) ? trimmed.slice(0, trimmed.length - unit.length).trim() : trimmed;
        try {
            const parsed = Number.fromLocaleString(locale, cleaned);
            if (isFinite(parsed))
                return Math.max(minVal, Math.min(maxVal, Math.round(parsed)));
        } catch (e) {}
        return fallback;
    }

    function _syncSpinEditor(spin: var, targetValue: int): void {
        if (!spin)
            return;
        try {
            root._syncingSpinBoxes = true;
            spin.focus = false;
            spin.value = targetValue;
            if (spin.contentItem && spin.contentItem.text !== undefined) {
                spin.contentItem.text = spin.textFromValue(targetValue, spin.locale);
                spin.contentItem.text = Qt.binding(() => spin.displayText);
            }
        } finally {
            root._syncingSpinBoxes = false;
        }
    }

    function _familyLabel(family: string): string {
        return family === "" ? PlacementI18n.i18n("Default font") : family;
    }

    function _styleNameLooksSlanted(name: string): bool {
        const lower = name.toLowerCase();
        return lower.indexOf("italic") !== -1 || lower.indexOf("oblique") !== -1;
    }

    function _dedupStyles(family: string, styles: var): var {
        if (!root._fonts || !styles)
            return [];
        const byKey = {};
        const order = [];
        for (let i = 0; i < styles.length; ++i) {
            const name = String(styles[i]);
            const italic = root._fonts.fontStyleItalic(family, name);
            const key = root._fonts.fontStyleWeight(family, name) + ":" + italic;
            if (byKey[key] === undefined) {
                byKey[key] = name;
                order.push(key);
            } else if (root._styleNameLooksSlanted(name) === italic && root._styleNameLooksSlanted(byKey[key]) !== italic) {
                byKey[key] = name;
            }
        }
        const result = [];
        for (let j = 0; j < order.length; ++j)
            result.push(byKey[order[j]]);
        return result;
    }

    function _findMatchingStyle(): string {
        if (!root._fonts || root._availableStyles.length === 0)
            return "";
        for (let i = 0; i < root._availableStyles.length; ++i) {
            const sw = root._fonts.fontStyleWeight(root._draftFamily, root._availableStyles[i]);
            const si = root._fonts.fontStyleItalic(root._draftFamily, root._availableStyles[i]);
            if (sw === root._requestedWeight && si === root._requestedItalic) {
                root._draftWeight = sw;
                root._draftItalic = si;
                return root._availableStyles[i];
            }
        }
        let bestIdx = 0;
        let bestDist = 9999;
        for (let j = 0; j < root._availableStyles.length; ++j) {
            const w = root._fonts.fontStyleWeight(root._draftFamily, root._availableStyles[j]);
            const it = root._fonts.fontStyleItalic(root._draftFamily, root._availableStyles[j]);
            const dist = Math.abs(w - root._requestedWeight) + (it !== root._requestedItalic ? 500 : 0);
            if (dist < bestDist) {
                bestDist = dist;
                bestIdx = j;
            }
        }
        root._draftWeight = root._fonts.fontStyleWeight(root._draftFamily, root._availableStyles[bestIdx]);
        root._draftItalic = root._fonts.fontStyleItalic(root._draftFamily, root._availableStyles[bestIdx]);
        return root._availableStyles[bestIdx];
    }

    function _updateFontStyles(): void {
        if (root._draftFamily === "" || !root._fonts) {
            root._availableStyles = [];
            root._draftStyle = "";
            return;
        }
        root._availableStyles = root._dedupStyles(root._draftFamily, root._fonts.fontStylesForFamily(root._draftFamily));
        root._draftStyle = root._findMatchingStyle();
    }

    function _selectFontFamily(family: string): void {
        root._draftChoice = family;
        root._draftFamily = family === "" ? root._defaultFontFamily : family;
        root._updateFontStyles();
    }

    function _selectFontStyle(style: string): void {
        root._draftStyle = style;
        if (!root._fonts)
            return;
        root._draftWeight = root._fonts.fontStyleWeight(root._draftFamily, style);
        root._draftItalic = root._fonts.fontStyleItalic(root._draftFamily, style);
        root._requestedWeight = root._draftWeight;
        root._requestedItalic = root._draftItalic;
    }

    function _openFontPicker(): void {
        root._draftWeight = root._fontWeight;
        root._draftItalic = root._fontItalic;
        root._draftUnderline = root._fontUnderline;
        root._draftStrikeout = root._fontStrikeout;
        root._requestedWeight = root._fontWeight;
        root._requestedItalic = root._fontItalic;
        if (root._allFontFamilies.length === 0)
            root._allFontFamilies = Qt.fontFamilies();
        root._fontSearch = "";
        fontSearchField.clear();
        root._selectFontFamily(root._fontFamily);
        fontPickerPopup.open();
    }

    function _handleFontSearchConfirm(event: var): void {
        if (event.isAutoRepeat) {
            event.accepted = true;
            return;
        }
        if (root._fontSearch.trim().length > 0) {
            if (root._visibleFamilies.length > 0 && root._draftChoice !== root._visibleFamilies[0]) {
                fontFamilyList.currentIndex = 0;
                root._selectFontFamily(root._visibleFamilies[0]);
                fontFamilyList.positionViewAtIndex(0, ListView.Contain);
                event.accepted = true;
                return;
            }
            if (root._visibleFamilies.length === 0) {
                event.accepted = true;
                return;
            }
        }
        event.accepted = false;
    }

    Connections {
        target: root.controller

        function onChanged() {
            root._rev = root._rev + 1;
        }
    }

    component ThemeColorRow: SettingRow {
        id: colorRow

        required property string anchor
        required property color themeColor
        property bool stripAlpha: false
        property string swatchAccessibleName: ""
        property string colorButtonObjectName: ""

        readonly property string searchAnchor: colorRow.anchor
        readonly property string _stored: root._stringValue(colorRow.anchor)
        readonly property bool _followsTheme: colorRow._stored === ""

        objectName: "row_" + colorRow.anchor
        modified: !colorRow._followsTheme
        onReset: {
            root._reset(colorRow.anchor);
            swatchButton.forceActiveFocus();
        }

        Component.onCompleted: scroller.registerSearchAnchor(colorRow.searchAnchor, colorRow)
        Component.onDestruction: scroller.unregisterSearchAnchor(colorRow.searchAnchor, colorRow)

        Row {
            spacing: Metrics.space8

            Text {
                anchors.verticalCenter: parent.verticalCenter
                visible: colorRow._followsTheme
                text: PlacementI18n.i18n("Color scheme")
                textFormat: Text.PlainText
                color: Theme.muted
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textLabel
                font.weight: Metrics.weightBody
            }

            ColorButton {
                id: swatchButton

                objectName: colorRow.colorButtonObjectName !== "" ? colorRow.colorButtonObjectName : (colorRow.anchor + "Button")
                anchors.verticalCenter: parent.verticalCenter
                text: colorRow.swatchAccessibleName !== "" ? colorRow.swatchAccessibleName : colorRow.text
                alpha: !colorRow.stripAlpha
                showValue: !colorRow._followsTheme
                onEdited: root._setValue(colorRow.anchor, root._toHexArgb(color, colorRow.stripAlpha))

                Binding {
                    target: swatchButton
                    property: "color"
                    value: colorRow._followsTheme ? colorRow.themeColor : colorRow._stored
                    when: !swatchButton.open
                    restoreMode: Binding.RestoreNone
                }
            }
        }
    }

    component PercentRow: SettingRow {
        id: percentRow

        required property string anchor
        property string accessibleName: ""
        property int stepSize: 1

        readonly property string searchAnchor: percentRow.anchor
        readonly property var meta: root._meta(percentRow.anchor)

        objectName: "row_" + percentRow.anchor
        modified: root._isModified(percentRow.anchor)
        onReset: root._reset(percentRow.anchor)

        Component.onCompleted: scroller.registerSearchAnchor(percentRow.searchAnchor, percentRow)
        Component.onDestruction: scroller.unregisterSearchAnchor(percentRow.searchAnchor, percentRow)

        Style.Slider {
            id: percentSlider

            objectName: percentRow.anchor + "Slider"
            from: Math.round(Number(percentRow.meta.minimum ?? 0) * 100)
            to: Math.round(Number(percentRow.meta.maximum ?? 1) * 100)
            stepSize: percentRow.stepSize
            decimals: 0
            suffix: PlacementI18n.i18nc("percent unit", "%")
            Accessible.name: percentRow.accessibleName !== "" ? percentRow.accessibleName : percentRow.text
            onMoved: root._setValue(percentRow.anchor, Math.round(value) / 100)

            Binding {
                target: percentSlider
                property: "value"
                value: root._percentValue(percentRow.anchor)
                when: !percentSlider.pressed
                restoreMode: Binding.RestoreNone
            }
        }
    }

    component PixelSpinRow: SettingRow {
        id: spinRow

        required property string anchor
        property string accessibleName: ""

        readonly property string searchAnchor: spinRow.anchor
        readonly property var meta: root._meta(spinRow.anchor)
        readonly property int minVal: Math.round(Number(spinRow.meta.minimum ?? 0))
        readonly property int maxVal: Math.round(Number(spinRow.meta.maximum ?? 100))

        objectName: "row_" + spinRow.anchor
        modified: root._isModified(spinRow.anchor)
        onReset: {
            try {
                root._syncingSpinBoxes = true;
                pixelSpin.focus = false;
            } finally {
                root._syncingSpinBoxes = false;
            }
            root._reset(spinRow.anchor);
            root._syncSpinEditor(pixelSpin, root._intValue(spinRow.anchor, spinRow.minVal));
        }

        Component.onCompleted: scroller.registerSearchAnchor(spinRow.searchAnchor, spinRow)
        Component.onDestruction: scroller.unregisterSearchAnchor(spinRow.searchAnchor, spinRow)

        Style.SpinBox {
            id: pixelSpin

            objectName: spinRow.anchor + "Spin"
            width: 140
            from: spinRow.minVal
            to: spinRow.maxVal
            editable: true
            validator: null
            suffix: PlacementI18n.i18nc("pixel unit", "px")
            valueFromText: (text, locale) => root._parseIntSpin(text, locale, pixelSpin.value, spinRow.minVal, spinRow.maxVal)
            Accessible.name: spinRow.accessibleName !== "" ? spinRow.accessibleName : spinRow.text
            onValueModified: {
                if (root._syncingSpinBoxes)
                    return;
                root._setValue(spinRow.anchor, value);
            }

            Binding {
                target: pixelSpin
                property: "value"
                value: root._intValue(spinRow.anchor, spinRow.minVal)
                when: !pixelSpin.activeFocus
                restoreMode: Binding.RestoreNone
            }
        }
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

            // ── Colors ───────────────────────────────────────────────────
            SettingSection {
                id: colorsSection

                readonly property string searchAnchor: "colors"

                objectName: "sectionColors"
                text: PlacementI18n.i18n("Colors")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, colorsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, colorsSection)

                SettingGroup {
                    width: parent.width

                    ThemeColorRow {
                        anchor: "highlightColor"
                        text: PlacementI18n.i18n("Highlight color")
                        swatchAccessibleName: PlacementI18n.i18nc("@action:button", "Zone highlight color")
                        stripAlpha: true
                        themeColor: PlacementContext.settings ? Qt.rgba(PlacementContext.settings.highlightColor.r, PlacementContext.settings.highlightColor.g, PlacementContext.settings.highlightColor.b, 1) : Theme.accent
                    }

                    ThemeColorRow {
                        anchor: "inactiveColor"
                        text: PlacementI18n.i18n("Inactive color")
                        swatchAccessibleName: PlacementI18n.i18nc("@action:button", "Inactive zone color")
                        stripAlpha: true
                        themeColor: PlacementContext.settings ? Qt.rgba(PlacementContext.settings.inactiveColor.r, PlacementContext.settings.inactiveColor.g, PlacementContext.settings.inactiveColor.b, 1) : Theme.muted
                    }

                    ThemeColorRow {
                        anchor: "borderColor"
                        text: PlacementI18n.i18n("Border color")
                        swatchAccessibleName: PlacementI18n.i18nc("@action:button", "Zone border color")
                        stripAlpha: false
                        themeColor: PlacementContext.settings ? PlacementContext.settings.borderColor : Theme.line
                    }
                }
            }

            // ── Opacity ──────────────────────────────────────────────────
            SettingSection {
                id: opacitySection

                readonly property string searchAnchor: "opacity"

                objectName: "sectionOpacity"
                text: PlacementI18n.i18n("Opacity")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, opacitySection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, opacitySection)

                SettingGroup {
                    width: parent.width

                    PercentRow {
                        anchor: "activeOpacity"
                        text: PlacementI18n.i18n("Active opacity")
                        accessibleName: PlacementI18n.i18n("Active opacity")
                    }

                    PercentRow {
                        anchor: "inactiveOpacity"
                        text: PlacementI18n.i18n("Inactive opacity")
                        accessibleName: PlacementI18n.i18n("Inactive opacity")
                    }
                }
            }

            // ── Border ───────────────────────────────────────────────────
            SettingSection {
                id: borderSection

                readonly property string searchAnchor: "border"

                objectName: "sectionBorder"
                text: PlacementI18n.i18n("Border")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, borderSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, borderSection)

                SettingGroup {
                    width: parent.width

                    PixelSpinRow {
                        anchor: "borderWidth"
                        text: PlacementI18n.i18n("Border width")
                        accessibleName: PlacementI18n.i18n("Border width")
                    }

                    PixelSpinRow {
                        anchor: "borderRadius"
                        text: PlacementI18n.i18n("Corner radius")
                        accessibleName: PlacementI18n.i18n("Corner radius")
                    }
                }
            }

            // ── Zone labels ──────────────────────────────────────────────
            SettingSection {
                id: labelsSection

                readonly property string searchAnchor: "zoneLabels"

                objectName: "sectionZoneLabels"
                text: PlacementI18n.i18n("Zone labels")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, labelsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, labelsSection)

                SettingGroup {
                    width: parent.width

                    ThemeColorRow {
                        anchor: "labelColor"
                        text: PlacementI18n.i18n("Label color")
                        swatchAccessibleName: PlacementI18n.i18nc("@action:button", "Zone label text color")
                        stripAlpha: false
                        themeColor: PlacementContext.settings ? PlacementContext.settings.labelFontColor : Theme.text
                    }

                    SettingRow {
                        id: fontRow

                        readonly property string searchAnchor: "font"

                        objectName: "row_font"
                        text: PlacementI18n.i18n("Font")
                        modified: !root._fontIsDefault || root._isModified("labelScale")
                        onReset: {
                            if (root.controller)
                                root.controller.resetAnchors(root._fontAnchors.concat(["labelScale"]));
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, fontRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, fontRow)

                        Style.Button {
                            id: fontButton

                            objectName: "labelFontButton"
                            text: root._fontFamily !== "" ? root._fontFamily : PlacementI18n.i18n("Default font")
                            font.family: root._fontFamily !== "" ? root._fontFamily : root._defaultFontFamily
                            font.weight: root._fontWeight
                            font.italic: root._fontItalic
                            font.underline: root._fontUnderline
                            font.strikeout: root._fontStrikeout
                            Accessible.name: PlacementI18n.i18n("Font")
                            onClicked: root._openFontPicker()
                        }
                    }

                    PercentRow {
                        anchor: "labelScale"
                        text: PlacementI18n.i18n("Label scale")
                        accessibleName: PlacementI18n.i18n("Label scale")
                        stepSize: 5
                    }
                }
            }

            // ── Effects ──────────────────────────────────────────────────
            SettingSection {
                id: effectsSection

                readonly property string searchAnchor: "effects"

                objectName: "sectionEffects"
                text: PlacementI18n.i18n("Effects")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, effectsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, effectsSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: zoneNumbersRow

                        readonly property string searchAnchor: "zoneNumbers"

                        objectName: "row_zoneNumbers"
                        text: PlacementI18n.i18n("Zone numbers")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, zoneNumbersRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, zoneNumbersRow)

                        Style.Switch {
                            id: zoneNumbersSwitch

                            objectName: "zoneNumbersSwitch"
                            Accessible.name: PlacementI18n.i18n("Show zone numbers")
                            onToggled: root._setValue("zoneNumbers", checked)

                            Binding {
                                target: zoneNumbersSwitch
                                property: "checked"
                                value: root._boolValue("zoneNumbers")
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: flashOnSwitchRow

                        readonly property string searchAnchor: "flashOnLayoutSwitch"

                        objectName: "row_flashOnLayoutSwitch"
                        text: PlacementI18n.i18n("Flash on layout switch")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, flashOnSwitchRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, flashOnSwitchRow)

                        Style.Switch {
                            id: flashOnSwitch

                            objectName: "flashOnLayoutSwitchSwitch"
                            Accessible.name: PlacementI18n.i18n("Flash zones on layout switch")
                            onToggled: root._setValue("flashOnLayoutSwitch", checked)

                            Binding {
                                target: flashOnSwitch
                                property: "checked"
                                value: root._boolValue("flashOnLayoutSwitch")
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }
        }
    }

    // ── Font picker modal dialog ─────────────────────────────────────────
    T.Popup {
        id: fontPickerPopup

        objectName: "overlayFontPickerPopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: root._overlay ?? root
        anchors.centerIn: parent
        width: {
            const host = root._overlay ?? parent;
            return Math.min(500, host && host.width > 0 ? Math.max(320, host.width - 2 * Metrics.pageMargin) : 500);
        }
        height: {
            const host = root._overlay ?? parent;
            return Math.min(fontPickerCard.implicitHeight, host && host.height > 0 ? Math.max(300, host.height - 2 * Metrics.pageMargin) : fontPickerCard.implicitHeight);
        }

        onOpened: {
            fontSearchField.forceActiveFocus();
            const row = root._visibleFamilies.indexOf(root._draftChoice);
            if (row >= 0) {
                fontFamilyList.currentIndex = row;
                fontFamilyList.positionViewAtIndex(row, ListView.Center);
            }
            const styleIdx = root._availableStyles.indexOf(root._draftStyle);
            if (styleIdx >= 0) {
                fontStyleList.currentIndex = styleIdx;
                fontStyleList.positionViewAtIndex(styleIdx, ListView.Center);
            }
        }
        onClosed: {
            if (root.visible && fontButton.visible && fontButton.enabled)
                fontButton.forceActiveFocus(Qt.OtherFocusReason);
        }
        onVisibleChanged: PlacementWindow.holdHistoryInput(root, fontPickerPopup, visible)
        Component.onDestruction: PlacementWindow.holdHistoryInput(root, fontPickerPopup, false)

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: fontPickerCard

            readonly property real _maxHeight: {
                const host = root._overlay ?? fontPickerPopup.parent;
                return host && host.height > 0 ? Math.max(0, host.height - 2 * Metrics.pageMargin) : 640;
            }
            // A low window has no room for the size of the sample.
            readonly property real _listHeight: Math.max(64, Math.min(156, _maxHeight - (previewSizeRow.visible ? 450 : 384)))

            objectName: "overlayFontPickerCard"
            width: fontPickerPopup.width
            title: PlacementI18n.i18n("Choose Label Font")
            text: PlacementI18n.i18n("Typeface and style for zone labels")
            acceptText: PlacementI18n.i18n("Apply")
            rejectText: PlacementI18n.i18n("Cancel")
            onAccepted: {
                if (!fontPickerPopup.opened || !root._values)
                    return;
                root._setValue("labelFontFamily", root._draftChoice);
                root._setValue("labelFontWeight", root._draftWeight);
                root._setValue("labelFontItalic", root._requestedItalic);
                root._setValue("labelFontUnderline", root._draftUnderline);
                root._setValue("labelFontStrikeout", root._draftStrikeout);
                fontPickerPopup.close();
            }
            onRejected: fontPickerPopup.close()

            SearchField {
                id: fontSearchField

                objectName: "overlayFontSearchField"
                width: parent.width
                placeholderText: PlacementI18n.i18n("Search fonts")
                onTextChanged: root._fontSearch = text
                Keys.onDownPressed: event => {
                    if (fontFamilyList.count > 0) {
                        const targetIdx = root._fontSearch.trim().length > 0 ? 0 : Math.max(0, root._visibleFamilies.indexOf(root._draftChoice));
                        fontFamilyList.currentIndex = targetIdx;
                        root._selectFontFamily(root._visibleFamilies[targetIdx]);
                        fontFamilyList.positionViewAtIndex(targetIdx, ListView.Contain);
                        fontFamilyList.forceActiveFocus();
                        event.accepted = true;
                    }
                }
                Keys.onReturnPressed: event => root._handleFontSearchConfirm(event)
                Keys.onEnterPressed: event => root._handleFontSearchConfirm(event)
            }

            Row {
                width: parent.width
                spacing: Metrics.space8

                Column {
                    width: Math.floor((parent.width - Metrics.space8) * 0.6)
                    spacing: Metrics.space4

                    Text {
                        text: PlacementI18n.i18n("Family")
                        textFormat: Text.PlainText
                        color: Theme.muted
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textLabel
                        font.weight: Metrics.weightStrong
                    }

                    Rectangle {
                        id: familyFrame

                        width: parent.width
                        height: fontPickerCard._listHeight
                        radius: Metrics.radiusInner
                        color: Theme.field
                        border.width: Metrics.lineWidth
                        border.color: Theme.line

                        FocusRing {
                            target: familyFrame
                            around: familyFrame.radius
                            visible: fontFamilyList.activeFocus
                        }

                        ListView {
                            id: fontFamilyList

                            objectName: "overlayFontFamilyList"
                            anchors.fill: parent
                            anchors.margins: Metrics.space4
                            model: root._visibleFamilies
                            clip: true
                            activeFocusOnTab: true
                            boundsBehavior: Flickable.StopAtBounds
                            Accessible.role: Accessible.List
                            Accessible.name: PlacementI18n.i18n("Family")

                            T.ScrollIndicator.vertical: Style.ScrollIndicator {}

                            Keys.onUpPressed: event => {
                                if (count <= 0)
                                    return;
                                const cur = root._visibleFamilies.indexOf(root._draftChoice);
                                const next = cur > 0 ? cur - 1 : 0;
                                currentIndex = next;
                                root._selectFontFamily(root._visibleFamilies[next]);
                                positionViewAtIndex(next, ListView.Contain);
                                event.accepted = true;
                            }
                            Keys.onDownPressed: event => {
                                if (count <= 0)
                                    return;
                                const cur = root._visibleFamilies.indexOf(root._draftChoice);
                                const next = cur >= 0 ? Math.min(count - 1, cur + 1) : 0;
                                currentIndex = next;
                                root._selectFontFamily(root._visibleFamilies[next]);
                                positionViewAtIndex(next, ListView.Contain);
                                event.accepted = true;
                            }

                            delegate: Rectangle {
                                id: famItem

                                required property int index
                                required property string modelData
                                readonly property bool selected: root._draftChoice === famItem.modelData

                                width: ListView.view ? ListView.view.width : 0
                                height: Metrics.controlHeight
                                radius: Metrics.radiusInner
                                color: selected ? Theme.tint(Theme.accent, 0.22) : famHover.hovered ? Theme.hover : "transparent"

                                Accessible.role: Accessible.ListItem
                                Accessible.name: root._familyLabel(famItem.modelData)
                                Accessible.selected: famItem.selected

                                HoverHandler {
                                    id: famHover
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: {
                                        fontFamilyList.currentIndex = famItem.index;
                                        root._selectFontFamily(famItem.modelData);
                                        fontFamilyList.forceActiveFocus();
                                    }
                                }

                                Text {
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.leftMargin: Metrics.space8
                                    anchors.rightMargin: Metrics.space8
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: root._familyLabel(famItem.modelData)
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                    color: Theme.text
                                    font.family: famItem.modelData !== "" ? famItem.modelData : root._defaultFontFamily
                                    font.pixelSize: Metrics.textBody
                                    font.weight: famItem.selected ? Metrics.weightStrong : Metrics.weightBody
                                }
                            }
                        }
                    }
                }

                Column {
                    width: parent.width - Math.floor((parent.width - Metrics.space8) * 0.6) - Metrics.space8
                    spacing: Metrics.space4

                    Text {
                        text: PlacementI18n.i18n("Style")
                        textFormat: Text.PlainText
                        color: Theme.muted
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textLabel
                        font.weight: Metrics.weightStrong
                    }

                    Rectangle {
                        id: styleFrame

                        width: parent.width
                        height: fontPickerCard._listHeight
                        radius: Metrics.radiusInner
                        color: Theme.field
                        border.width: Metrics.lineWidth
                        border.color: Theme.line

                        FocusRing {
                            target: styleFrame
                            around: styleFrame.radius
                            visible: fontStyleList.activeFocus
                        }

                        ListView {
                            id: fontStyleList

                            objectName: "overlayFontStyleList"
                            anchors.fill: parent
                            anchors.margins: Metrics.space4
                            model: root._availableStyles
                            clip: true
                            activeFocusOnTab: true
                            boundsBehavior: Flickable.StopAtBounds
                            Accessible.role: Accessible.List
                            Accessible.name: PlacementI18n.i18n("Style")

                            T.ScrollIndicator.vertical: Style.ScrollIndicator {}

                            Keys.onUpPressed: event => {
                                if (count <= 0)
                                    return;
                                const cur = root._availableStyles.indexOf(root._draftStyle);
                                const next = cur > 0 ? cur - 1 : 0;
                                fontStyleList.currentIndex = next;
                                root._selectFontStyle(root._availableStyles[next]);
                                fontStyleList.positionViewAtIndex(next, ListView.Contain);
                                event.accepted = true;
                            }
                            Keys.onDownPressed: event => {
                                if (count <= 0)
                                    return;
                                const cur = root._availableStyles.indexOf(root._draftStyle);
                                const next = cur >= 0 && cur + 1 < count ? cur + 1 : count - 1;
                                fontStyleList.currentIndex = next;
                                root._selectFontStyle(root._availableStyles[next]);
                                fontStyleList.positionViewAtIndex(next, ListView.Contain);
                                event.accepted = true;
                            }

                            delegate: Rectangle {
                                id: styleItem

                                required property int index
                                required property string modelData
                                readonly property bool selected: root._draftStyle === styleItem.modelData

                                width: ListView.view ? ListView.view.width : 0
                                height: Metrics.controlHeight
                                radius: Metrics.radiusInner
                                color: selected ? Theme.tint(Theme.accent, 0.22) : styleHover.hovered ? Theme.hover : "transparent"

                                Accessible.role: Accessible.ListItem
                                Accessible.name: styleItem.modelData
                                Accessible.selected: styleItem.selected

                                HoverHandler {
                                    id: styleHover
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: {
                                        fontStyleList.currentIndex = styleItem.index;
                                        root._selectFontStyle(styleItem.modelData);
                                        fontStyleList.forceActiveFocus();
                                    }
                                }

                                Text {
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.leftMargin: Metrics.space8
                                    anchors.rightMargin: Metrics.space8
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: styleItem.modelData
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                    color: Theme.text
                                    font.family: Metrics.fontUi
                                    font.pixelSize: Metrics.textBody
                                    font.weight: styleItem.selected ? Metrics.weightStrong : Metrics.weightBody
                                }
                            }
                        }
                    }
                }
            }

            Row {
                width: parent.width
                spacing: Metrics.space12

                Style.CheckBox {
                    id: italicCheck

                    objectName: "overlayFontItalicCheck"
                    text: PlacementI18n.i18n("Italic")
                    onToggled: {
                        root._requestedItalic = checked;
                        root._updateFontStyles();
                    }

                    Binding {
                        target: italicCheck
                        property: "checked"
                        value: root._requestedItalic
                        restoreMode: Binding.RestoreNone
                    }
                }

                Style.CheckBox {
                    id: underlineCheck

                    objectName: "overlayFontUnderlineCheck"
                    text: PlacementI18n.i18n("Underline")
                    onToggled: root._draftUnderline = checked

                    Binding {
                        target: underlineCheck
                        property: "checked"
                        value: root._draftUnderline
                        restoreMode: Binding.RestoreNone
                    }
                }

                Style.CheckBox {
                    id: strikeoutCheck

                    objectName: "overlayFontStrikeoutCheck"
                    text: PlacementI18n.i18n("Strikeout")
                    onToggled: root._draftStrikeout = checked

                    Binding {
                        target: strikeoutCheck
                        property: "checked"
                        value: root._draftStrikeout
                        restoreMode: Binding.RestoreNone
                    }
                }
            }

            FontPreviewSizeRow {
                id: previewSizeRow

                objectName: "overlayFontPreviewSizeRow"
                width: parent.width
                visible: fontPickerCard._maxHeight >= 520
            }

            Rectangle {
                width: parent.width
                height: 72
                radius: Metrics.radiusInner
                color: Theme.desktop
                clip: true

                Text {
                    anchors.centerIn: parent
                    objectName: "overlayFontPreviewText"
                    text: PlacementI18n.i18n("AaBbCc 123")
                    textFormat: Text.PlainText
                    color: Theme.text
                    font.family: root._draftFamily !== "" ? root._draftFamily : root._defaultFontFamily
                    font.pixelSize: previewSizeRow.value
                    font.weight: root._draftWeight
                    font.italic: root._requestedItalic
                    font.underline: root._draftUnderline
                    font.strikeout: root._draftStrikeout
                }
            }
        }
    }
}
