// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Scrolling > Tabs: the indicator drawn alongside a tabbed column (style,
// position, label font, size and spacing, and colors).
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject _values: root.controller ? root.controller.values : null
    readonly property QtObject _fonts: root.controller && root.controller.parts ? root.controller.parts.fonts : null
    readonly property var _scrollConsts: root.controller && root.controller.parts ? root.controller.parts.scrollingConstants : ({})
    readonly property Item _overlay: T.Overlay.overlay

    readonly property var _styleOptions: root.controller ? root.controller.options("tabIndicatorStyle") : []
    readonly property var _positionOptions: root.controller ? root.controller.options("tabIndicatorPosition") : []

    property int _rev: 0
    property bool _syncingSpinBoxes: false

    readonly property bool _indicatorOn: root._boolValue("tabIndicatorEnabled")
    readonly property int _tabCornerRadiusPill: Math.round(Number(root._scrollConsts.tabCornerRadiusPill ?? -1))
    readonly property int _tabCornerRadiusOfStyle: Math.round(Number(root._scrollConsts.tabCornerRadiusOfStyle ?? -2))
    readonly property int _cornerRadius: root._intValue("tabIndicatorCornerRadius", 2)

    readonly property var _fontAnchors: ["tabIndicatorFontFamily", "tabIndicatorFontWeight", "tabIndicatorFontItalic", "tabIndicatorFontUnderline", "tabIndicatorFontStrikeout"]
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

    readonly property string _defaultFontFamily: Metrics.fontUi

    readonly property var _visibleFamilies: {
        const rows = [""].concat(root._allFontFamilies);
        const q = root._fontSearch.trim().toLowerCase();
        if (q.length === 0)
            return rows;
        return rows.filter(f => root._familyLabel(f).toLowerCase().indexOf(q) !== -1);
    }

    readonly property string _fontFamily: root._stringValue("tabIndicatorFontFamily")
    readonly property int _fontWeight: root._intValue("tabIndicatorFontWeight", Font.DemiBold)
    readonly property bool _fontItalic: root._boolValue("tabIndicatorFontItalic")
    readonly property bool _fontUnderline: root._boolValue("tabIndicatorFontUnderline")
    readonly property bool _fontStrikeout: root._boolValue("tabIndicatorFontStrikeout")

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    // The setter of the style is hand-written on Settings: it also drops a
    // stored thickness or corner radius that is the one of the other style.
    function setTabIndicatorStyle(v: int): void {
        PlacementContext.settings.scrollingTabIndicatorStyle = v;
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
            return fallback;
        const n = Number(root._values[anchor]);
        return isFinite(n) ? Math.round(n) : fallback;
    }

    function _realValue(anchor: string, fallback: real): real {
        void root._rev;
        if (!root._values || root._values[anchor] === undefined)
            return fallback;
        const n = Number(root._values[anchor]);
        return isFinite(n) ? n : fallback;
    }

    function _stringValue(anchor: string): string {
        void root._rev;
        return root._values ? String(root._values[anchor] ?? "") : "";
    }

    function _isModified(anchor: string): bool {
        void root._rev;
        if (!root.controller || !root._values)
            return false;
        if (anchor === "tabIndicatorWidth") {
            const style = root._intValue("tabIndicatorStyle", 1);
            return root._intValue(anchor, 4) !== (style === 0 ? 28 : 4);
        }
        if (anchor === "tabIndicatorCornerRadius") {
            const style = root._intValue("tabIndicatorStyle", 1);
            return root._intValue(anchor, 2) !== (style === 0 ? 6 : 2);
        }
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

    function _optionIndex(options: var, value: int): int {
        if (!options || options.length === 0)
            return 0;
        for (let i = 0; i < options.length; ++i) {
            if (Number(options[i].value) === value)
                return i;
        }
        return 0;
    }

    function _toHexArgb(c: color, opaque: bool): string {
        function pad(v: real): string {
            return Math.max(0, Math.min(255, Math.round(v * 255))).toString(16).padStart(2, "0");
        }
        const a = opaque ? "FF" : pad(c.a);
        return ("#" + a + pad(c.r) + pad(c.g) + pad(c.b)).toUpperCase();
    }

    function _parsePxSpin(text: string, locale: var, fallback: int, minVal: int, maxVal: int): int {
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

    function _clearSpinFocus(spin: var): void {
        if (!spin)
            return;
        try {
            root._syncingSpinBoxes = true;
            spin.focus = false;
        } finally {
            root._syncingSpinBoxes = false;
        }
    }

    function _familyLabel(family: string): string {
        return family === "" ? PlacementI18n.i18n("System font") : family;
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
        fontPickerPopup._focusReturn = root.Window.activeFocusItem ?? fontButton;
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

        function onChanged(): void {
            root._rev = root._rev + 1;
        }
    }

    component ChoiceRow: SettingRow {
        id: choiceRow

        required property string anchor
        property var setter: null
        required property var optionsModel
        property string accessibleName: ""

        readonly property string searchAnchor: choiceRow.anchor

        objectName: "row_" + choiceRow.anchor
        modified: root._isModified(choiceRow.anchor)
        onReset: root._reset(choiceRow.anchor)

        Component.onCompleted: scroller.registerSearchAnchor(choiceRow.searchAnchor, choiceRow)
        Component.onDestruction: scroller.unregisterSearchAnchor(choiceRow.searchAnchor, choiceRow)

        Style.ComboBox {
            id: rowCombo

            objectName: choiceRow.anchor + "Combo"
            width: 220
            model: choiceRow.optionsModel.map(o => o.text)
            Accessible.name: choiceRow.accessibleName !== "" ? choiceRow.accessibleName : choiceRow.text
            onModelChanged: {
                if (!popup.visible && count > 0)
                    currentIndex = root._optionIndex(choiceRow.optionsModel, root._intValue(choiceRow.anchor, 0));
            }
            onActivated: idx => {
                if (idx >= 0 && idx < choiceRow.optionsModel.length) {
                    const v = Number(choiceRow.optionsModel[idx].value);
                    if (choiceRow.setter)
                        choiceRow.setter(v);
                    else
                        root._setValue(choiceRow.anchor, v);
                }
            }

            Binding {
                target: rowCombo
                property: "currentIndex"
                value: root._optionIndex(choiceRow.optionsModel, root._intValue(choiceRow.anchor, 0))
                when: !rowCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: rowCombo.popup
                property: "width"
                value: Math.max(rowCombo.width, 260)
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: rowCombo.popup
                property: "x"
                value: rowCombo.width - rowCombo.popup.width
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: rowCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: rowCombo.popup
                property: "rightMargin"
                value: Metrics.space8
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
            root._clearSpinFocus(pixelSpin);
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
            valueFromText: (text, locale) => root._parsePxSpin(text, locale, pixelSpin.value, spinRow.minVal, spinRow.maxVal)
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

    component ThemeColorRow: SettingRow {
        id: colorRow

        required property string anchor
        required property color themeColor
        property string swatchAccessibleName: ""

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

                objectName: colorRow.anchor + "Button"
                anchors.verticalCenter: parent.verticalCenter
                text: colorRow.swatchAccessibleName !== "" ? colorRow.swatchAccessibleName : colorRow.text
                alpha: true
                showValue: !colorRow._followsTheme
                onEdited: root._setValue(colorRow.anchor, root._toHexArgb(color, false))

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

                readonly property string searchAnchor: "tabIndicator"

                objectName: "sectionTabIndicator"
                text: PlacementI18n.i18n("Tab indicator")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, tabIndicatorSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, tabIndicatorSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: tabIndicatorEnabledRow

                        readonly property string searchAnchor: "tabIndicatorEnabled"

                        objectName: "row_tabIndicatorEnabled"
                        text: PlacementI18n.i18n("Show the tab indicator")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, tabIndicatorEnabledRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, tabIndicatorEnabledRow)

                        Style.Switch {
                            id: tabIndicatorEnabledSwitch

                            objectName: "tabIndicatorEnabledSwitch"
                            Accessible.name: PlacementI18n.i18n("Show the tab indicator")
                            onToggled: root._setValue("tabIndicatorEnabled", checked)

                            Binding {
                                target: tabIndicatorEnabledSwitch
                                property: "checked"
                                value: root._indicatorOn
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: hideSingleRow

                        readonly property string searchAnchor: "tabIndicatorHideWhenSingleTab"

                        objectName: "row_tabIndicatorHideWhenSingleTab"
                        text: PlacementI18n.i18n("Hide it for a single window")
                        enabled: root._indicatorOn
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, hideSingleRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, hideSingleRow)

                        Style.Switch {
                            id: hideSingleSwitch

                            objectName: "tabIndicatorHideWhenSingleTabSwitch"
                            Accessible.name: PlacementI18n.i18n("Hide the tab indicator for a single window")
                            onToggled: root._setValue("tabIndicatorHideWhenSingleTab", checked)

                            Binding {
                                target: hideSingleSwitch
                                property: "checked"
                                value: root._boolValue("tabIndicatorHideWhenSingleTab")
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    ChoiceRow {
                        anchor: "tabIndicatorStyle"
                        setter: root.setTabIndicatorStyle
                        text: PlacementI18n.i18n("Style")
                        accessibleName: PlacementI18n.i18n("Tab indicator style")
                        enabled: root._indicatorOn
                        optionsModel: root._styleOptions
                    }

                    ChoiceRow {
                        anchor: "tabIndicatorPosition"
                        text: PlacementI18n.i18n("Position")
                        accessibleName: PlacementI18n.i18n("Tab indicator position")
                        enabled: root._indicatorOn
                        optionsModel: root._positionOptions
                    }

                    SettingRow {
                        id: fontRow

                        readonly property string searchAnchor: "tabIndicatorFont"

                        objectName: "row_tabIndicatorFont"
                        text: PlacementI18n.i18n("Font")
                        enabled: root._indicatorOn
                        modified: !root._fontIsDefault
                        onReset: {
                            if (root.controller)
                                root.controller.resetAnchors(root._fontAnchors);
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, fontRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, fontRow)

                        Style.Button {
                            id: fontButton

                            objectName: "tabIndicatorFontButton"
                            text: root._fontFamily !== "" ? root._fontFamily : PlacementI18n.i18n("System font")
                            font.family: root._fontFamily !== "" ? root._fontFamily : root._defaultFontFamily
                            font.weight: root._fontWeight
                            font.italic: root._fontItalic
                            font.underline: root._fontUnderline
                            font.strikeout: root._fontStrikeout
                            icon.name: "text"
                            Accessible.name: PlacementI18n.i18n("Tab label font: %1", root._fontFamily !== "" ? root._fontFamily : PlacementI18n.i18n("System font"))
                            onClicked: root._openFontPicker()
                        }
                    }
                }
            }

            // ── Size and spacing ─────────────────────────────────────────
            SettingSection {
                id: sizingSection

                readonly property string searchAnchor: "tabIndicatorSizing"

                objectName: "sectionTabIndicatorSizing"
                text: PlacementI18n.i18n("Size and spacing")
                active: root._indicatorOn

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, sizingSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, sizingSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: placeWithinRow

                        readonly property string searchAnchor: "tabIndicatorPlaceWithinColumn"

                        objectName: "row_tabIndicatorPlaceWithinColumn"
                        text: PlacementI18n.i18n("Make room inside the column")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, placeWithinRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, placeWithinRow)

                        Style.Switch {
                            id: placeWithinSwitch

                            objectName: "tabIndicatorPlaceWithinColumnSwitch"
                            Accessible.name: PlacementI18n.i18n("Make room for the tab indicator inside the column")
                            onToggled: root._setValue("tabIndicatorPlaceWithinColumn", checked)

                            Binding {
                                target: placeWithinSwitch
                                property: "checked"
                                value: root._boolValue("tabIndicatorPlaceWithinColumn")
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    PixelSpinRow {
                        anchor: "tabIndicatorGap"
                        text: PlacementI18n.i18n("Gap")
                        accessibleName: PlacementI18n.i18n("Gap around the tab indicator")
                    }

                    PixelSpinRow {
                        anchor: "tabIndicatorWidth"
                        text: PlacementI18n.i18n("Thickness")
                        accessibleName: PlacementI18n.i18n("Tab indicator thickness")
                    }

                    SettingRow {
                        id: lengthRow

                        readonly property string searchAnchor: "tabIndicatorLength"
                        readonly property var meta: root._meta(searchAnchor)

                        objectName: "row_tabIndicatorLength"
                        text: PlacementI18n.i18n("Length")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, lengthRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, lengthRow)

                        Style.Slider {
                            id: lengthSlider

                            objectName: "tabIndicatorLengthSlider"
                            from: Math.round(Number(lengthRow.meta.minimum ?? 0.05) * 100)
                            to: Math.round(Number(lengthRow.meta.maximum ?? 1.0) * 100)
                            stepSize: Math.max(1, Math.round(Number(root._scrollConsts.tabLengthStep ?? 0.05) * 100))
                            decimals: 0
                            suffix: PlacementI18n.i18nc("percent unit", "%")
                            Accessible.name: PlacementI18n.i18n("Tab indicator length")
                            onMoved: root._setValue("tabIndicatorLength", Math.round(value) / 100)

                            Binding {
                                target: lengthSlider
                                property: "value"
                                value: Math.round(root._realValue("tabIndicatorLength", 0.5) * 100)
                                when: !lengthSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    PixelSpinRow {
                        anchor: "tabIndicatorGapsBetweenTabs"
                        text: PlacementI18n.i18n("Gap between tabs")
                        accessibleName: PlacementI18n.i18n("Gap between tabs")
                    }

                    SettingRow {
                        id: fullyRoundedRow

                        readonly property string searchAnchor: "tabIndicatorFullyRounded"

                        objectName: "row_tabIndicatorFullyRounded"
                        text: PlacementI18n.i18n("Fully rounded tabs")
                        modified: root._cornerRadius === root._tabCornerRadiusPill
                        onReset: {
                            root._clearSpinFocus(tabCornerRadiusSpin);
                            root._setValue("tabIndicatorCornerRadius", root._tabCornerRadiusOfStyle);
                            root._syncSpinEditor(tabCornerRadiusSpin, Math.max(0, root._cornerRadius));
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, fullyRoundedRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, fullyRoundedRow)

                        Style.Switch {
                            id: fullyRoundedSwitch

                            objectName: "tabIndicatorFullyRoundedSwitch"
                            Accessible.name: PlacementI18n.i18n("Fully rounded tabs")
                            onToggled: {
                                root._clearSpinFocus(tabCornerRadiusSpin);
                                root._setValue("tabIndicatorCornerRadius", checked ? root._tabCornerRadiusPill : root._tabCornerRadiusOfStyle);
                            }

                            Binding {
                                target: fullyRoundedSwitch
                                property: "checked"
                                value: root._cornerRadius === root._tabCornerRadiusPill
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: cornerRadiusRow

                        readonly property string searchAnchor: "tabIndicatorCornerRadius"
                        readonly property var meta: root._meta(searchAnchor)
                        readonly property int maxVal: Math.round(Number(meta.maximum ?? 64))

                        objectName: "row_tabIndicatorCornerRadius"
                        text: PlacementI18n.i18n("Corner radius")
                        visible: root._cornerRadius !== root._tabCornerRadiusPill
                        modified: root._isModified(searchAnchor)
                        onReset: {
                            root._clearSpinFocus(tabCornerRadiusSpin);
                            root._reset(searchAnchor);
                            root._syncSpinEditor(tabCornerRadiusSpin, Math.max(0, root._cornerRadius));
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, cornerRadiusRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, cornerRadiusRow)

                        Style.SpinBox {
                            id: tabCornerRadiusSpin

                            objectName: "tabIndicatorCornerRadiusSpin"
                            width: 140
                            from: 0
                            to: cornerRadiusRow.maxVal
                            stepSize: 1
                            editable: true
                            validator: null
                            suffix: PlacementI18n.i18nc("pixel unit", "px")
                            valueFromText: (text, locale) => root._parsePxSpin(text, locale, tabCornerRadiusSpin.value, 0, cornerRadiusRow.maxVal)
                            Accessible.name: PlacementI18n.i18n("Tab corner radius")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                root._setValue("tabIndicatorCornerRadius", value);
                            }

                            Binding {
                                target: tabCornerRadiusSpin
                                property: "value"
                                value: Math.max(0, root._cornerRadius)
                                when: !tabCornerRadiusSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Colors ───────────────────────────────────────────────────
            SettingSection {
                id: colorsSection

                readonly property string searchAnchor: "tabIndicatorColors"

                objectName: "sectionTabIndicatorColors"
                text: PlacementI18n.i18n("Colors")
                active: root._indicatorOn

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, colorsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, colorsSection)

                SettingGroup {
                    width: parent.width

                    ThemeColorRow {
                        anchor: "tabIndicatorActiveColor"
                        text: PlacementI18n.i18n("Active tab")
                        themeColor: Theme.accent
                    }

                    ThemeColorRow {
                        anchor: "tabIndicatorInactiveColor"
                        text: PlacementI18n.i18n("Inactive tabs")
                        themeColor: root._intValue("tabIndicatorStyle", 0) === 0 ? "transparent" : Theme.tint(Theme.text, 0.35)
                    }

                    ThemeColorRow {
                        anchor: "tabIndicatorUrgentColor"
                        text: PlacementI18n.i18n("Urgent tab")
                        themeColor: Theme.danger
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
        margins: Metrics.space8
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: root._overlay ?? root
        anchors.centerIn: parent
        width: {
            const host = root._overlay ?? parent;
            const maxW = host && host.width > 0 ? Math.max(0, host.width - 2 * fontPickerPopup.margins) : 500;
            return Math.min(500, maxW);
        }
        height: {
            const host = root._overlay ?? parent;
            const maxH = host && host.height > 0 ? Math.max(0, host.height - 2 * fontPickerPopup.margins) : fontPickerCard.implicitHeight;
            return Math.min(fontPickerCard.implicitHeight, maxH);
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
            const target = (fontPickerPopup._focusReturn && fontPickerPopup._focusReturn.parent && fontPickerPopup._focusReturn.visible && fontPickerPopup._focusReturn.enabled) ? fontPickerPopup._focusReturn : fontButton;
            fontPickerPopup._focusReturn = null;
            if (root.visible && target && target.visible && target.enabled)
                target.forceActiveFocus(Qt.OtherFocusReason);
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
                return host && host.height > 0 ? Math.max(0, host.height - 2 * fontPickerPopup.margins) : 640;
            }
            // A low window has no room for the size of the sample.
            readonly property real _listHeight: Math.max(64, Math.min(156, _maxHeight - (previewSizeRow.visible ? 450 : 384)))

            objectName: "tabFontPickerCard"
            width: fontPickerPopup.width
            title: PlacementI18n.i18n("Choose Tab Font")
            text: PlacementI18n.i18n("Typeface and style for tab labels")
            acceptText: PlacementI18n.i18n("Apply")
            rejectText: PlacementI18n.i18n("Cancel")
            onAccepted: {
                if (!fontPickerPopup.opened || !root._values)
                    return;
                root._setValue("tabIndicatorFontFamily", root._draftChoice);
                root._setValue("tabIndicatorFontWeight", root._draftWeight);
                root._setValue("tabIndicatorFontItalic", root._requestedItalic);
                root._setValue("tabIndicatorFontUnderline", root._draftUnderline);
                root._setValue("tabIndicatorFontStrikeout", root._draftStrikeout);
                fontPickerPopup.close();
            }
            onRejected: fontPickerPopup.close()

            SearchField {
                id: fontSearchField

                objectName: "tabFontSearchField"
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

                            objectName: "tabFontFamilyList"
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
                            Keys.onPressed: event => {
                                if (count <= 0)
                                    return;
                                if (event.key === Qt.Key_Home || event.key === Qt.Key_End) {
                                    const next = event.key === Qt.Key_Home ? 0 : count - 1;
                                    currentIndex = next;
                                    root._selectFontFamily(root._visibleFamilies[next]);
                                    positionViewAtIndex(next, ListView.Contain);
                                    event.accepted = true;
                                }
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

                            objectName: "tabFontStyleList"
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
                                const next = cur >= 0 ? Math.min(count - 1, cur + 1) : 0;
                                fontStyleList.currentIndex = next;
                                root._selectFontStyle(root._availableStyles[next]);
                                fontStyleList.positionViewAtIndex(next, ListView.Contain);
                                event.accepted = true;
                            }
                            Keys.onPressed: event => {
                                if (count <= 0)
                                    return;
                                if (event.key === Qt.Key_Home || event.key === Qt.Key_End) {
                                    const next = event.key === Qt.Key_Home ? 0 : count - 1;
                                    fontStyleList.currentIndex = next;
                                    root._selectFontStyle(root._availableStyles[next]);
                                    fontStyleList.positionViewAtIndex(next, ListView.Contain);
                                    event.accepted = true;
                                }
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

                    objectName: "tabFontItalicCheck"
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

                    objectName: "tabFontUnderlineCheck"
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

                    objectName: "tabFontStrikeoutCheck"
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

                objectName: "tabFontPreviewSizeRow"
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
                    objectName: "tabFontPreviewText"
                    text: PlacementI18n.i18n("Active tab label")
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
