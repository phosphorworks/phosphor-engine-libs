// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Appearance → Decorations → General: window borders, opacity and tint,
// title bars, focus fade, window filtering, blur quality, per-monitor gaps,
// and decoration performance controls.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject _values: root.controller ? root.controller.values : null
    readonly property QtObject view: root.controller && root.controller.parts ? root.controller.parts.view : null
    readonly property QtObject scope: root.controller && root.controller.parts ? root.controller.parts.scope : null
    readonly property QtObject overrides: root.controller && root.controller.parts ? root.controller.parts.overrides : null
    readonly property bool appliesWindowAppearance: root.controller && root.controller.parts ? Boolean(root.controller.parts.appliesWindowAppearance) : true
    readonly property bool advancedMode: root.view !== null && Boolean(root.view.advancedMode)

    property int _rev: 0
    property bool _syncingSpinBoxes: false

    // Per-monitor gap override state
    readonly property string _scopeScreenName: root.scope ? String(root.scope.scopeScreenName || "") : ""
    readonly property bool _isPerScreen: root._scopeScreenName !== ""
    property var _perScreenOverrides: ({})
    property bool _hasGapOverrides: false

    readonly property var _borderScopeOptions: root.controller ? root.controller.options("borderScope") : []
    readonly property var _opacityTintScopeOptions: root.controller ? root.controller.options("opacityTintScope") : []
    readonly property var _hideTitleBarsScopeOptions: root.controller ? root.controller.options("hideTitleBarsScope") : []

    readonly property var blurQualityOptions: [
        {
            "text": PlacementI18n.i18nc("@item:inlistbox decoration blur quality", "Low"),
            "value": 0.5
        },
        {
            "text": PlacementI18n.i18nc("@item:inlistbox decoration blur quality", "Balanced"),
            "value": 1.0
        },
        {
            "text": PlacementI18n.i18nc("@item:inlistbox decoration blur quality", "High"),
            "value": 2.0
        }
    ]

    readonly property var _screenBarItems: {
        if (!root.scope || !root.scope.screens)
            return [];
        const raw = root.scope.screens;
        const seen = {};
        const out = [];
        for (let i = 0; i < raw.length; ++i) {
            const entry = raw[i];
            if (!entry)
                continue;
            const nm = String(entry.name || "");
            const phys = root.scope.physicalScreenId ? String(root.scope.physicalScreenId(nm) || nm) : nm;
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

    readonly property bool _bordersOn: root._boolValue("borders")
    readonly property bool _opacityTintOn: root._boolValue("opacityTint")
    readonly property bool _hideTitleBarsOn: root._boolValue("hideTitleBars")
    readonly property bool _pauseWhenIdleOn: root._boolValue("decorationPauseWhenIdle")
    readonly property bool _perSideOuterGaps: Boolean(root._gapValue("perSideOuterGaps", "UsePerSideOuterGap"))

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

    function _doubleValue(anchor: string, fallback: real): real {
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

    function _optionIndex(options: var, value: var): int {
        if (!options || options.length === 0)
            return 0;
        for (let i = 0; i < options.length; ++i) {
            if (options[i].value === value)
                return i;
        }
        return 0;
    }

    function blurQualityIndex(value: real): int {
        if (!isFinite(value))
            return 1;
        let best = 0;
        for (let i = 1; i < root.blurQualityOptions.length; ++i) {
            if (Math.abs(root.blurQualityOptions[i].value - value) < Math.abs(root.blurQualityOptions[best].value - value))
                best = i;
        }
        return best;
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

    function _parseThresholdSpin(text: string, locale: var, fallback: int, minVal: int, maxVal: int): int {
        const trimmed = text.trim();
        if (trimmed === "" || trimmed.toLowerCase() === PlacementI18n.i18n("Off").toLowerCase())
            return 0;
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

    function _reloadPerScreenGaps(): void {
        // Gate on _scopeScreenName directly rather than derived _isPerScreen so
        // the "" -> screen transition reads the freshly-scoped overrides.
        if (root._scopeScreenName === "" || !root.overrides) {
            root._perScreenOverrides = ({});
            root._hasGapOverrides = false;
        } else {
            root._perScreenOverrides = root.overrides.overrides(root._scopeScreenName);
            root._hasGapOverrides = root.overrides.hasOverrides(root._scopeScreenName, "gap") === true;
        }
        root._syncSpinEditor(primaryGapRow.spinControl, root._gapIntValue("primaryGap", "InnerGap"));
        root._syncSpinEditor(outerGapRow.spinControl, root._gapIntValue("outerGap", "OuterGap"));
        root._syncSpinEditor(outerGapTopRow.spinControl, root._gapIntValue("outerGapTop", "OuterGapTop"));
        root._syncSpinEditor(outerGapBottomRow.spinControl, root._gapIntValue("outerGapBottom", "OuterGapBottom"));
        root._syncSpinEditor(outerGapLeftRow.spinControl, root._gapIntValue("outerGapLeft", "OuterGapLeft"));
        root._syncSpinEditor(outerGapRightRow.spinControl, root._gapIntValue("outerGapRight", "OuterGapRight"));
    }

    function _gapValue(anchor: string, overrideKey: string): var {
        void root._rev;
        if (root._scopeScreenName !== "" && root._perScreenOverrides && root._perScreenOverrides.hasOwnProperty(overrideKey))
            return root._perScreenOverrides[overrideKey];
        return root._values ? root._values[anchor] : 0;
    }

    function _gapIntValue(anchor: string, overrideKey: string): int {
        const n = Number(root._gapValue(anchor, overrideKey) ?? 0);
        return isFinite(n) ? Math.round(n) : 0;
    }

    function _writeGap(anchor: string, overrideKey: string, value: var): void {
        if (root._scopeScreenName !== "" && root.overrides)
            root.overrides.setOverride(root._scopeScreenName, overrideKey, value);
        else
            root._setValue(anchor, value);
    }

    on_ScopeScreenNameChanged: root._reloadPerScreenGaps()
    Component.onCompleted: root._reloadPerScreenGaps()

    Connections {
        target: root.controller

        function onChanged() {
            root._rev = root._rev + 1;
        }
    }

    Connections {
        target: root.overrides

        function onChanged() {
            root._reloadPerScreenGaps();
        }
    }

    component ThemeColorRow: SettingRow {
        id: colorRow

        required property string anchor
        required property color themeColor
        property bool stripAlpha: false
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

    component ScopeComboRow: SettingRow {
        id: scopeRow

        required property string anchor
        required property var optionsModel
        property string accessibleName: ""

        readonly property string searchAnchor: scopeRow.anchor

        objectName: "row_" + scopeRow.anchor
        modified: root._isModified(scopeRow.anchor)
        onReset: root._reset(scopeRow.anchor)

        Component.onCompleted: scroller.registerSearchAnchor(scopeRow.searchAnchor, scopeRow)
        Component.onDestruction: scroller.unregisterSearchAnchor(scopeRow.searchAnchor, scopeRow)

        Style.ComboBox {
            id: scopeCombo

            objectName: scopeRow.anchor + "Combo"
            width: 256
            model: scopeRow.optionsModel.map(o => o.text)
            Accessible.name: scopeRow.accessibleName !== "" ? scopeRow.accessibleName : scopeRow.text
            onModelChanged: {
                if (!popup.visible && count > 0)
                    currentIndex = root._optionIndex(scopeRow.optionsModel, root._stringValue(scopeRow.anchor));
            }
            onActivated: idx => {
                if (idx >= 0 && idx < scopeRow.optionsModel.length)
                    root._setValue(scopeRow.anchor, scopeRow.optionsModel[idx].value);
            }

            Binding {
                target: scopeCombo
                property: "currentIndex"
                value: root._optionIndex(scopeRow.optionsModel, root._stringValue(scopeRow.anchor))
                when: !scopeCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: scopeCombo.popup
                property: "width"
                value: Math.max(scopeCombo.width, 280)
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: scopeCombo.popup
                property: "x"
                value: scopeCombo.width - scopeCombo.popup.width
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: scopeCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: scopeCombo.popup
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

    component PercentRow: SettingRow {
        id: percentRow

        required property string anchor
        property string accessibleName: ""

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
            stepSize: 1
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

    component GapSpinRow: SettingRow {
        id: gapRow

        required property string anchor
        required property string overrideKey
        property bool registerAnchor: true
        property string accessibleName: ""

        readonly property string searchAnchor: gapRow.anchor
        readonly property var meta: root._meta(gapRow.anchor)
        readonly property int minVal: Math.round(Number(gapRow.meta.minimum ?? 0))
        readonly property int maxVal: Math.round(Number(gapRow.meta.maximum ?? 100))
        readonly property alias spinControl: gapSpin

        objectName: "row_" + gapRow.anchor
        modified: !root._isPerScreen && root._isModified(gapRow.anchor)
        onReset: {
            try {
                root._syncingSpinBoxes = true;
                gapSpin.focus = false;
            } finally {
                root._syncingSpinBoxes = false;
            }
            root._reset(gapRow.anchor);
            root._syncSpinEditor(gapSpin, root._gapIntValue(gapRow.anchor, gapRow.overrideKey));
        }

        Component.onCompleted: {
            if (gapRow.registerAnchor)
                scroller.registerSearchAnchor(gapRow.searchAnchor, gapRow);
        }
        Component.onDestruction: {
            if (gapRow.registerAnchor)
                scroller.unregisterSearchAnchor(gapRow.searchAnchor, gapRow);
        }

        Style.SpinBox {
            id: gapSpin

            objectName: gapRow.anchor + "Spin"
            width: 140
            from: gapRow.minVal
            to: gapRow.maxVal
            editable: true
            validator: null
            suffix: PlacementI18n.i18nc("pixel unit", "px")
            valueFromText: (text, locale) => root._parseIntSpin(text, locale, gapSpin.value, gapRow.minVal, gapRow.maxVal)
            Accessible.name: gapRow.accessibleName !== "" ? gapRow.accessibleName : gapRow.text
            onValueModified: {
                if (root._syncingSpinBoxes)
                    return;
                root._writeGap(gapRow.anchor, gapRow.overrideKey, value);
            }

            Binding {
                target: gapSpin
                property: "value"
                value: root._gapIntValue(gapRow.anchor, gapRow.overrideKey)
                when: !gapSpin.activeFocus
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

            // ── Borders ──────────────────────────────────────────────────
            SettingSection {
                id: bordersSection

                visible: root.appliesWindowAppearance
                readonly property string searchAnchor: "borders"

                objectName: "sectionBorders"
                text: PlacementI18n.i18n("Borders")
                active: root._bordersOn

                trailing: Style.Switch {
                    id: bordersSwitch

                    objectName: "bordersSwitch"
                    Accessible.name: PlacementI18n.i18n("Borders")
                    onToggled: root._setValue("borders", checked)

                    Binding {
                        target: bordersSwitch
                        property: "checked"
                        value: root._bordersOn
                        restoreMode: Binding.RestoreNone
                    }
                }

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, bordersSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, bordersSection)

                Text {
                    width: parent.width
                    text: PlacementI18n.i18n("Windows that use custom decoration shaders show those instead of this border.")
                    textFormat: Text.PlainText
                    wrapMode: Text.WordWrap
                    color: Theme.muted
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textLabel
                    font.weight: Metrics.weightBody
                }

                SettingGroup {
                    width: parent.width

                    PixelSpinRow {
                        anchor: "borderWidth"
                        text: PlacementI18n.i18n("Border width")
                        accessibleName: PlacementI18n.i18n("Border width")
                    }

                    PixelSpinRow {
                        anchor: "cornerRadius"
                        text: PlacementI18n.i18n("Corner radius")
                        accessibleName: PlacementI18n.i18n("Corner radius")
                    }

                    ThemeColorRow {
                        anchor: "activeBorderColor"
                        text: PlacementI18n.i18n("Active border color")
                        swatchAccessibleName: PlacementI18n.i18nc("@action:button", "Active border color")
                        stripAlpha: false
                        themeColor: PlacementContext.settings ? PlacementContext.settings.highlightColor : Theme.accent
                    }

                    ThemeColorRow {
                        anchor: "inactiveBorderColor"
                        text: PlacementI18n.i18n("Inactive border color")
                        swatchAccessibleName: PlacementI18n.i18nc("@action:button", "Inactive border color")
                        stripAlpha: false
                        themeColor: PlacementContext.settings ? PlacementContext.settings.inactiveColor : Theme.muted
                    }

                    ScopeComboRow {
                        visible: root.advancedMode
                        anchor: "borderScope"
                        text: PlacementI18n.i18n("Apply to")
                        accessibleName: PlacementI18n.i18n("Apply borders to")
                        optionsModel: root._borderScopeOptions
                    }
                }
            }

            // ── Opacity and tint ─────────────────────────────────────────
            SettingSection {
                id: opacityTintSection

                visible: root.appliesWindowAppearance
                readonly property string searchAnchor: "opacityTint"

                objectName: "sectionOpacityTint"
                text: PlacementI18n.i18n("Opacity and tint")
                active: root._opacityTintOn

                trailing: Style.Switch {
                    id: opacityTintSwitch

                    objectName: "opacityTintSwitch"
                    Accessible.name: PlacementI18n.i18n("Opacity and tint")
                    onToggled: root._setValue("opacityTint", checked)

                    Binding {
                        target: opacityTintSwitch
                        property: "checked"
                        value: root._opacityTintOn
                        restoreMode: Binding.RestoreNone
                    }
                }

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, opacityTintSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, opacityTintSection)

                Text {
                    width: parent.width
                    text: PlacementI18n.i18n("Windows that use custom decoration shaders show those instead of this opacity and tint.")
                    textFormat: Text.PlainText
                    wrapMode: Text.WordWrap
                    color: Theme.muted
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textLabel
                    font.weight: Metrics.weightBody
                }

                SettingGroup {
                    width: parent.width

                    PercentRow {
                        anchor: "windowOpacity"
                        text: PlacementI18n.i18n("Opacity")
                        accessibleName: PlacementI18n.i18n("Opacity")
                    }

                    PercentRow {
                        anchor: "tintStrength"
                        text: PlacementI18n.i18n("Tint strength")
                        accessibleName: PlacementI18n.i18n("Tint strength")
                    }

                    ThemeColorRow {
                        anchor: "tintColor"
                        text: PlacementI18n.i18n("Tint color")
                        swatchAccessibleName: PlacementI18n.i18nc("@action:button", "Tint color")
                        stripAlpha: true
                        themeColor: PlacementContext.settings ? Qt.rgba(PlacementContext.settings.highlightColor.r, PlacementContext.settings.highlightColor.g, PlacementContext.settings.highlightColor.b, 1) : Theme.accent
                    }

                    ScopeComboRow {
                        visible: root.advancedMode
                        anchor: "opacityTintScope"
                        text: PlacementI18n.i18n("Apply to")
                        accessibleName: PlacementI18n.i18n("Apply opacity and tint to")
                        optionsModel: root._opacityTintScopeOptions
                    }
                }
            }

            // ── Decorations ──────────────────────────────────────────────
            SettingSection {
                id: decorationsSection

                visible: root.appliesWindowAppearance
                readonly property string searchAnchor: "decorations"

                objectName: "sectionDecorations"
                text: PlacementI18n.i18n("Decorations")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, decorationsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, decorationsSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: hideTitleBarsRow

                        readonly property string searchAnchor: "hideTitleBars"

                        objectName: "row_hideTitleBars"
                        text: PlacementI18n.i18n("Hide title bars")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, hideTitleBarsRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, hideTitleBarsRow)

                        Style.Switch {
                            id: hideTitleBarsSwitch

                            objectName: "hideTitleBarsSwitch"
                            Accessible.name: PlacementI18n.i18n("Hide title bars")
                            onToggled: root._setValue("hideTitleBars", checked)

                            Binding {
                                target: hideTitleBarsSwitch
                                property: "checked"
                                value: root._hideTitleBarsOn
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    ScopeComboRow {
                        visible: root.advancedMode
                        enabled: root._hideTitleBarsOn
                        anchor: "hideTitleBarsScope"
                        text: PlacementI18n.i18n("Apply to")
                        accessibleName: PlacementI18n.i18n("Hide title bars on")
                        optionsModel: root._hideTitleBarsScopeOptions
                    }

                    SettingRow {
                        id: focusFadeRow

                        readonly property string searchAnchor: "focusFadeDuration"
                        readonly property var meta: root._meta(searchAnchor)

                        objectName: "row_focusFadeDuration"
                        visible: root.advancedMode
                        text: PlacementI18n.i18n("Focus fade duration")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, focusFadeRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, focusFadeRow)

                        Style.Slider {
                            id: focusFadeSlider

                            objectName: "focusFadeDurationSlider"
                            from: Math.round(Number(focusFadeRow.meta.minimum ?? 0))
                            to: Math.round(Number(focusFadeRow.meta.maximum ?? 1000))
                            stepSize: 10
                            decimals: 0
                            suffix: PlacementI18n.i18nc("milliseconds, unit appended to a slider value", "ms")
                            Accessible.name: PlacementI18n.i18n("Focus fade duration")
                            onMoved: root._setValue("focusFadeDuration", Math.round(value))

                            Binding {
                                target: focusFadeSlider
                                property: "value"
                                value: root._intValue("focusFadeDuration", 0)
                                when: !focusFadeSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Window filtering (advanced) ──────────────────────────────
            SettingSection {
                id: windowFilteringSection

                visible: root.appliesWindowAppearance && advancedMode
                readonly property string searchAnchor: "windowFiltering"

                objectName: "sectionWindowFiltering"
                text: PlacementI18n.i18n("Window filtering")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, windowFilteringSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, windowFilteringSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: excludeTransientRow

                        readonly property string searchAnchor: "excludeTransient"

                        objectName: "row_excludeTransient"
                        text: PlacementI18n.i18n("Exclude transient windows")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, excludeTransientRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, excludeTransientRow)

                        Style.Switch {
                            id: excludeTransientSwitch

                            objectName: "excludeTransientSwitch"
                            Accessible.name: PlacementI18n.i18n("Exclude transient windows from decorations")
                            onToggled: root._setValue("excludeTransient", checked)

                            Binding {
                                target: excludeTransientSwitch
                                property: "checked"
                                value: root._boolValue("excludeTransient")
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: minWidthRow

                        readonly property string searchAnchor: "minimumWindowWidth"
                        readonly property var meta: root._meta(searchAnchor)
                        readonly property int minVal: Math.round(Number(meta.minimum ?? 0))
                        readonly property int maxVal: Math.round(Number(meta.maximum ?? 2000))

                        objectName: "row_minimumWindowWidth"
                        text: PlacementI18n.i18n("Minimum window width")
                        modified: root._isModified(searchAnchor)
                        onReset: {
                            try {
                                root._syncingSpinBoxes = true;
                                minWidthSpin.focus = false;
                            } finally {
                                root._syncingSpinBoxes = false;
                            }
                            root._reset(searchAnchor);
                            root._syncSpinEditor(minWidthSpin, root._intValue(searchAnchor, 0));
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, minWidthRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, minWidthRow)

                        Style.SpinBox {
                            id: minWidthSpin

                            objectName: "minimumWindowWidthSpin"
                            width: 148
                            from: minWidthRow.minVal
                            to: minWidthRow.maxVal
                            stepSize: 10
                            editable: true
                            validator: null
                            suffix: value > 0 ? PlacementI18n.i18nc("pixel unit", "px") : ""
                            textFromValue: (value, locale) => value <= 0 ? PlacementI18n.i18n("Off") : Number(value).toLocaleString(locale, "f", 0)
                            valueFromText: (text, locale) => root._parseThresholdSpin(text, locale, minWidthSpin.value, minWidthRow.minVal, minWidthRow.maxVal)
                            Accessible.name: PlacementI18n.i18n("Minimum window width for decorations")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                root._setValue("minimumWindowWidth", value);
                            }

                            Binding {
                                target: minWidthSpin
                                property: "value"
                                value: root._intValue("minimumWindowWidth", 0)
                                when: !minWidthSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: minHeightRow

                        readonly property string searchAnchor: "minimumWindowHeight"
                        readonly property var meta: root._meta(searchAnchor)
                        readonly property int minVal: Math.round(Number(meta.minimum ?? 0))
                        readonly property int maxVal: Math.round(Number(meta.maximum ?? 2000))

                        objectName: "row_minimumWindowHeight"
                        text: PlacementI18n.i18n("Minimum window height")
                        modified: root._isModified(searchAnchor)
                        onReset: {
                            try {
                                root._syncingSpinBoxes = true;
                                minHeightSpin.focus = false;
                            } finally {
                                root._syncingSpinBoxes = false;
                            }
                            root._reset(searchAnchor);
                            root._syncSpinEditor(minHeightSpin, root._intValue(searchAnchor, 0));
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, minHeightRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, minHeightRow)

                        Style.SpinBox {
                            id: minHeightSpin

                            objectName: "minimumWindowHeightSpin"
                            width: 148
                            from: minHeightRow.minVal
                            to: minHeightRow.maxVal
                            stepSize: 10
                            editable: true
                            validator: null
                            suffix: value > 0 ? PlacementI18n.i18nc("pixel unit", "px") : ""
                            textFromValue: (value, locale) => value <= 0 ? PlacementI18n.i18n("Off") : Number(value).toLocaleString(locale, "f", 0)
                            valueFromText: (text, locale) => root._parseThresholdSpin(text, locale, minHeightSpin.value, minHeightRow.minVal, minHeightRow.maxVal)
                            Accessible.name: PlacementI18n.i18n("Minimum window height for decorations")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                root._setValue("minimumWindowHeight", value);
                            }

                            Binding {
                                target: minHeightSpin
                                property: "value"
                                value: root._intValue("minimumWindowHeight", 0)
                                when: !minHeightSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Blur ─────────────────────────────────────────────────────
            SettingSection {
                id: blurSection

                readonly property string searchAnchor: "decorationBlur"

                objectName: "sectionDecorationBlur"
                text: PlacementI18n.i18n("Blur")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, blurSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, blurSection)

                Text {
                    width: parent.width
                    text: PlacementI18n.i18n("This applies to windows that use decoration shader packs with blur.")
                    textFormat: Text.PlainText
                    wrapMode: Text.WordWrap
                    color: Theme.muted
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textLabel
                    font.weight: Metrics.weightBody
                }

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: blurQualityRow

                        readonly property string searchAnchor: "decorationBlurQuality"

                        objectName: "row_decorationBlurQuality"
                        text: PlacementI18n.i18n("Blur quality")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, blurQualityRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, blurQualityRow)

                        Style.ComboBox {
                            id: blurQualityCombo

                            objectName: "decorationBlurQualityCombo"
                            width: 180
                            model: root.blurQualityOptions.map(o => o.text)
                            Accessible.name: PlacementI18n.i18n("Blur quality")
                            onModelChanged: {
                                if (!popup.visible && count > 0)
                                    currentIndex = root.blurQualityIndex(root._doubleValue("decorationBlurQuality", 1.0));
                            }
                            onActivated: idx => {
                                if (idx >= 0 && idx < root.blurQualityOptions.length)
                                    root._setValue("decorationBlurQuality", root.blurQualityOptions[idx].value);
                            }

                            Binding {
                                target: blurQualityCombo
                                property: "currentIndex"
                                value: root.blurQualityIndex(root._doubleValue("decorationBlurQuality", 1.0))
                                when: !blurQualityCombo.popup.visible
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: blurQualityCombo.popup
                                property: "width"
                                value: Math.max(blurQualityCombo.width, 200)
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: blurQualityCombo.popup
                                property: "x"
                                value: blurQualityCombo.width - blurQualityCombo.popup.width
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: blurQualityCombo.popup
                                property: "leftMargin"
                                value: Metrics.space8
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: blurQualityCombo.popup
                                property: "rightMargin"
                                value: Metrics.space8
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Gaps ─────────────────────────────────────────────────────
            SettingSection {
                id: gapsSection

                readonly property string searchAnchor: "gaps"

                objectName: "sectionGaps"
                text: PlacementI18n.i18n("Gaps")

                trailing: ScreenBar {
                    id: gapsScreenBar

                    objectName: "gapsScreenBar"
                    visible: root.scope !== null
                    screens: root._screenBarItems
                    currentScreen: root._scopeScreenName
                    currentScreenModified: root._hasGapOverrides
                    label: PlacementI18n.i18n("Monitor scope")
                    onScreenPicked: screenId => {
                        if (root.scope)
                            root.scope.scopeScreenName = screenId;
                    }
                    onResetScreenRequested: screenId => {
                        if (root.overrides)
                            root.overrides.clearOverrides(screenId, "gap");
                    }
                }

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, gapsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, gapsSection)

                SettingGroup {
                    width: parent.width

                    GapSpinRow {
                        id: primaryGapRow

                        anchor: "primaryGap"
                        overrideKey: "InnerGap"
                        text: PlacementI18n.i18n("Inner gap")
                        accessibleName: PlacementI18n.i18n("Inner gap")
                    }

                    GapSpinRow {
                        id: outerGapRow

                        visible: !root._perSideOuterGaps
                        anchor: "outerGap"
                        overrideKey: "OuterGap"
                        text: PlacementI18n.i18n("Outer gap")
                        accessibleName: PlacementI18n.i18n("Outer gap")
                    }

                    SettingRow {
                        id: perSideOuterGapsRow

                        readonly property string searchAnchor: "perSideOuterGaps"

                        objectName: "row_perSideOuterGaps"
                        text: PlacementI18n.i18n("Per-side outer gaps")
                        modified: !root._isPerScreen && root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, perSideOuterGapsRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, perSideOuterGapsRow)

                        Style.Switch {
                            id: perSideOuterGapsSwitch

                            objectName: "perSideOuterGapsSwitch"
                            Accessible.name: PlacementI18n.i18n("Set gaps per side")
                            onToggled: root._writeGap("perSideOuterGaps", "UsePerSideOuterGap", checked)

                            Binding {
                                target: perSideOuterGapsSwitch
                                property: "checked"
                                value: root._perSideOuterGaps
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    GapSpinRow {
                        id: outerGapTopRow

                        visible: root._perSideOuterGaps
                        registerAnchor: false
                        anchor: "outerGapTop"
                        overrideKey: "OuterGapTop"
                        text: PlacementI18n.i18n("Top")
                        accessibleName: PlacementI18n.i18nc("@label", "Top gap")
                    }

                    GapSpinRow {
                        id: outerGapBottomRow

                        visible: root._perSideOuterGaps
                        registerAnchor: false
                        anchor: "outerGapBottom"
                        overrideKey: "OuterGapBottom"
                        text: PlacementI18n.i18n("Bottom")
                        accessibleName: PlacementI18n.i18nc("@label", "Bottom gap")
                    }

                    GapSpinRow {
                        id: outerGapLeftRow

                        visible: root._perSideOuterGaps
                        registerAnchor: false
                        anchor: "outerGapLeft"
                        overrideKey: "OuterGapLeft"
                        text: PlacementI18n.i18n("Left")
                        accessibleName: PlacementI18n.i18nc("@label", "Left gap")
                    }

                    GapSpinRow {
                        id: outerGapRightRow

                        visible: root._perSideOuterGaps
                        registerAnchor: false
                        anchor: "outerGapRight"
                        overrideKey: "OuterGapRight"
                        text: PlacementI18n.i18n("Right")
                        accessibleName: PlacementI18n.i18nc("@label", "Right gap")
                    }
                }
            }

            // ── Performance (advanced) ───────────────────────────────────
            SettingSection {
                id: performanceSection

                visible: root.advancedMode
                readonly property string searchAnchor: "decorationPerformance"

                objectName: "sectionDecorationPerformance"
                text: PlacementI18n.i18n("Performance")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, performanceSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, performanceSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: animateFocusedOnlyRow

                        readonly property string searchAnchor: "decorationAnimateFocusedOnly"

                        objectName: "row_decorationAnimateFocusedOnly"
                        text: PlacementI18n.i18n("Animate only the active window")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, animateFocusedOnlyRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, animateFocusedOnlyRow)

                        Style.Switch {
                            id: animateFocusedOnlySwitch

                            objectName: "decorationAnimateFocusedOnlySwitch"
                            Accessible.name: PlacementI18n.i18n("Animate only the active window")
                            onToggled: root._setValue("decorationAnimateFocusedOnly", checked)

                            Binding {
                                target: animateFocusedOnlySwitch
                                property: "checked"
                                value: root._boolValue("decorationAnimateFocusedOnly")
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: suppressFullscreenRow

                        readonly property string searchAnchor: "decorationSuppressWhileFullscreen"

                        objectName: "row_decorationSuppressWhileFullscreen"
                        text: PlacementI18n.i18n("Stop while a window is fullscreen")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, suppressFullscreenRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, suppressFullscreenRow)

                        Style.Switch {
                            id: suppressFullscreenSwitch

                            objectName: "decorationSuppressWhileFullscreenSwitch"
                            Accessible.name: PlacementI18n.i18n("Stop while a window is fullscreen")
                            onToggled: root._setValue("decorationSuppressWhileFullscreen", checked)

                            Binding {
                                target: suppressFullscreenSwitch
                                property: "checked"
                                value: root._boolValue("decorationSuppressWhileFullscreen")
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: pauseWhenIdleRow

                        readonly property string searchAnchor: "decorationPauseWhenIdle"

                        objectName: "row_decorationPauseWhenIdle"
                        text: PlacementI18n.i18n("Pause while you are away")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, pauseWhenIdleRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, pauseWhenIdleRow)

                        Style.Switch {
                            id: pauseWhenIdleSwitch

                            objectName: "decorationPauseWhenIdleSwitch"
                            Accessible.name: PlacementI18n.i18n("Pause while you are away")
                            onToggled: root._setValue("decorationPauseWhenIdle", checked)

                            Binding {
                                target: pauseWhenIdleSwitch
                                property: "checked"
                                value: root._pauseWhenIdleOn
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: idleTimeoutRow

                        readonly property string searchAnchor: "decorationIdleTimeout"
                        readonly property var meta: root._meta(searchAnchor)

                        objectName: "row_decorationIdleTimeout"
                        text: PlacementI18n.i18n("Idle after")
                        enabled: root._pauseWhenIdleOn
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, idleTimeoutRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, idleTimeoutRow)

                        Style.Slider {
                            id: idleTimeoutSlider

                            objectName: "decorationIdleTimeoutSlider"
                            from: Math.round(Number(idleTimeoutRow.meta.minimum ?? 5))
                            to: Math.round(Number(idleTimeoutRow.meta.maximum ?? 3600))
                            stepSize: 5
                            decimals: 0
                            suffix: PlacementI18n.i18nc("seconds, unit appended to a slider value", "s")
                            Accessible.name: PlacementI18n.i18n("Idle after")
                            onMoved: root._setValue("decorationIdleTimeout", Math.round(value))

                            Binding {
                                target: idleTimeoutSlider
                                property: "value"
                                value: root._intValue("decorationIdleTimeout", 60)
                                when: !idleTimeoutSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }
        }
    }
}
