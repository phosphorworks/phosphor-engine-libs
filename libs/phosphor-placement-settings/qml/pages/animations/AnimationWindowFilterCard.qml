// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import "../../js/SearchAnchorHelpers.js" as SearchAnchors
import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief The animation window filter: which windows are eligible for any
 * animation at all (transient windows, notifications and OSDs, and the
 * minimum width / height thresholds), plus the explainer banner that sits
 * above it.
 *
 * Hosted by BOTH the advanced Animations -> General page and the simple-mode
 * Animations page.
 */
Column {
    id: card

    /// The ConfigPage of the host page. Its data has the four filter
    /// settings (animationsGeneralPageEntries()).
    required property QtObject controller

    property int _rev: 0
    property bool _syncingSpinBoxes: false
    property bool _writingMinWidth: false
    property bool _writingMinHeight: false
    property QtObject _anchorHost: null

    readonly property var _minWidthMeta: card._meta("minimumWindowWidth")
    readonly property var _minHeightMeta: card._meta("minimumWindowHeight")

    readonly property bool _excludeTransient: {
        void card._rev;
        return Boolean(card.controller && card.controller.values ? card.controller.values.excludeTransient : false);
    }
    readonly property bool _excludeNotificationsAndOsds: {
        void card._rev;
        return Boolean(card.controller && card.controller.values ? card.controller.values.excludeNotificationsAndOsds : false);
    }
    readonly property int _minimumWindowWidth: {
        void card._rev;
        if (!card.controller || !card.controller.values)
            return 0;
        const n = Number(card.controller.values.minimumWindowWidth ?? 0);
        return isFinite(n) ? Math.round(n) : 0;
    }
    readonly property int _minimumWindowHeight: {
        void card._rev;
        if (!card.controller || !card.controller.values)
            return 0;
        const n = Number(card.controller.values.minimumWindowHeight ?? 0);
        return isFinite(n) ? Math.round(n) : 0;
    }

    on_MinimumWindowWidthChanged: {
        if (!card._writingMinWidth && !card._syncingSpinBoxes)
            card._syncSpinEditor(minWidthSpin, card._minimumWindowWidth);
    }

    on_MinimumWindowHeightChanged: {
        if (!card._writingMinHeight && !card._syncingSpinBoxes)
            card._syncSpinEditor(minHeightSpin, card._minimumWindowHeight);
    }

    function _meta(anchor: string): var {
        return card.controller ? card.controller.meta(anchor) : ({});
    }

    function _isModified(anchor: string): bool {
        void card._rev;
        if (!card.controller || !card.controller.values)
            return false;
        const meta = card.controller.meta(anchor);
        if (!meta || meta.defaultValue === undefined)
            return false;
        const current = card.controller.values[anchor];
        const def = meta.defaultValue;
        if (typeof def === "boolean")
            return Boolean(current) !== def;
        if (typeof def === "number")
            return Math.abs(Number(current) - def) > 0.0001;
        return String(current ?? "") !== String(def ?? "");
    }

    function _resetAnchor(anchor: string): void {
        if (card.controller)
            card.controller.resetAnchors([anchor]);
    }

    function _parseThresholdSpin(text: string, locale: var, fallback: int, minVal: int, maxVal: int): int {
        const trimmed = text.trim();
        if (trimmed === "")
            return fallback;
        if (trimmed.toLowerCase() === PlacementI18n.i18n("Off").toLowerCase())
            return Math.max(minVal, Math.min(maxVal, 0));
        const pxUnit = PlacementI18n.i18nc("pixel unit", "px").toLowerCase();
        const cleaned = pxUnit.length > 0 && trimmed.toLowerCase().endsWith(pxUnit) ? trimmed.slice(0, trimmed.length - pxUnit.length).trim() : trimmed;
        try {
            const parsed = Number.fromLocaleString(locale, cleaned);
            if (isFinite(parsed))
                return Math.max(minVal, Math.min(maxVal, Math.round(parsed)));
        } catch (e) {}
        return fallback;
    }

    function _clearSpinFocus(spin: var): void {
        if (!spin)
            return;
        try {
            card._syncingSpinBoxes = true;
            spin.focus = false;
        } finally {
            card._syncingSpinBoxes = false;
        }
    }

    function _syncSpinEditor(spin: var, targetValue: int): void {
        if (!spin)
            return;
        try {
            card._syncingSpinBoxes = true;
            spin.focus = false;
            spin.value = targetValue;
            if (spin.contentItem && spin.contentItem.text !== undefined) {
                spin.contentItem.text = spin.textFromValue(targetValue, spin.locale);
                spin.contentItem.text = Qt.binding(() => spin.displayText);
            }
        } finally {
            card._syncingSpinBoxes = false;
        }
    }

    function _registerAnchors(): void {
        if (card._anchorHost)
            return;
        const host = SearchAnchors.pageFor(card);
        if (!host)
            return;
        card._anchorHost = host;
        host.registerSearchAnchor(windowFilteringSection.searchAnchor, windowFilteringSection);
        host.registerSearchAnchor(excludeTransientRow.searchAnchor, excludeTransientRow);
        host.registerSearchAnchor(excludeNotificationsRow.searchAnchor, excludeNotificationsRow);
        host.registerSearchAnchor(minWidthRow.searchAnchor, minWidthRow);
        host.registerSearchAnchor(minHeightRow.searchAnchor, minHeightRow);
    }

    function _unregisterAnchors(): void {
        const host = card._anchorHost;
        if (!host)
            return;
        card._anchorHost = null;
        SearchAnchors.unregisterAnchor(host, windowFilteringSection.searchAnchor, windowFilteringSection);
        SearchAnchors.unregisterAnchor(host, excludeTransientRow.searchAnchor, excludeTransientRow);
        SearchAnchors.unregisterAnchor(host, excludeNotificationsRow.searchAnchor, excludeNotificationsRow);
        SearchAnchors.unregisterAnchor(host, minWidthRow.searchAnchor, minWidthRow);
        SearchAnchors.unregisterAnchor(host, minHeightRow.searchAnchor, minHeightRow);
    }

    objectName: "animationWindowFilterCard"
    width: parent ? parent.width : 0
    spacing: Metrics.gapLoose

    Component.onCompleted: {
        card._registerAnchors();
        if (!card._anchorHost)
            Qt.callLater(card._registerAnchors);
    }
    Component.onDestruction: card._unregisterAnchors()

    Connections {
        target: card.controller

        function onChanged() {
            card._rev = card._rev + 1;
        }
    }

    InlineMessage {
        objectName: "animationWindowFilterBanner"
        width: parent.width
        kind: "info"
        text: PlacementI18n.i18n("Filtered windows are not animated. Use a Rule to keep a specific application animated even when a filter would exclude it.")
    }

    SettingSection {
        id: windowFilteringSection

        readonly property string searchAnchor: "windowFiltering"

        objectName: "sectionWindowFiltering"
        width: parent.width
        text: PlacementI18n.i18n("Window filtering")

        SettingGroup {
            width: parent.width

            SettingRow {
                id: excludeTransientRow

                readonly property string searchAnchor: "excludeTransient"

                objectName: "row_excludeTransient"
                width: parent.width
                text: PlacementI18n.i18n("Exclude transient windows")
                modified: card._isModified(searchAnchor)
                onReset: card._resetAnchor(searchAnchor)

                Style.Switch {
                    id: excludeTransientSwitch

                    objectName: "excludeTransientSwitch"
                    Accessible.name: PlacementI18n.i18n("Exclude transient windows from animations")
                    onToggled: {
                        if (card.controller && card.controller.values)
                            card.controller.values.excludeTransient = checked;
                    }

                    Binding {
                        target: excludeTransientSwitch
                        property: "checked"
                        value: card._excludeTransient
                        restoreMode: Binding.RestoreNone
                    }
                }
            }

            SettingRow {
                id: excludeNotificationsRow

                readonly property string searchAnchor: "excludeNotificationsAndOsds"

                objectName: "row_excludeNotificationsAndOsds"
                width: parent.width
                text: PlacementI18n.i18n("Exclude notifications and OSDs")
                modified: card._isModified(searchAnchor)
                onReset: card._resetAnchor(searchAnchor)

                Style.Switch {
                    id: excludeNotificationsSwitch

                    objectName: "excludeNotificationsAndOsdsSwitch"
                    Accessible.name: PlacementI18n.i18n("Exclude notifications and on-screen displays from animations")
                    onToggled: {
                        if (card.controller && card.controller.values)
                            card.controller.values.excludeNotificationsAndOsds = checked;
                    }

                    Binding {
                        target: excludeNotificationsSwitch
                        property: "checked"
                        value: card._excludeNotificationsAndOsds
                        restoreMode: Binding.RestoreNone
                    }
                }
            }

            SettingRow {
                id: minWidthRow

                readonly property string searchAnchor: "minimumWindowWidth"
                readonly property int minVal: Math.round(Number(card._minWidthMeta.minimum ?? 0))
                readonly property int maxVal: Math.round(Number(card._minWidthMeta.maximum ?? 2000))

                objectName: "row_minimumWindowWidth"
                width: parent.width
                text: PlacementI18n.i18n("Minimum window width")
                modified: card._isModified(searchAnchor)
                onReset: {
                    card._clearSpinFocus(minWidthSpin);
                    card._resetAnchor(searchAnchor);
                    card._syncSpinEditor(minWidthSpin, card._minimumWindowWidth);
                }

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
                    valueFromText: (text, locale) => card._parseThresholdSpin(text, locale, minWidthSpin.value, minWidthRow.minVal, minWidthRow.maxVal)
                    Accessible.name: PlacementI18n.i18n("Minimum window width for animations")
                    onValueModified: {
                        if (card._syncingSpinBoxes)
                            return;
                        if (card.controller && card.controller.values) {
                            card._writingMinWidth = true;
                            try {
                                card.controller.values.minimumWindowWidth = value;
                            } finally {
                                card._writingMinWidth = false;
                            }
                        }
                    }

                    Binding {
                        target: minWidthSpin
                        property: "value"
                        value: card._minimumWindowWidth
                        when: !minWidthSpin.activeFocus
                        restoreMode: Binding.RestoreNone
                    }
                }
            }

            SettingRow {
                id: minHeightRow

                readonly property string searchAnchor: "minimumWindowHeight"
                readonly property int minVal: Math.round(Number(card._minHeightMeta.minimum ?? 0))
                readonly property int maxVal: Math.round(Number(card._minHeightMeta.maximum ?? 2000))

                objectName: "row_minimumWindowHeight"
                width: parent.width
                text: PlacementI18n.i18n("Minimum window height")
                modified: card._isModified(searchAnchor)
                onReset: {
                    card._clearSpinFocus(minHeightSpin);
                    card._resetAnchor(searchAnchor);
                    card._syncSpinEditor(minHeightSpin, card._minimumWindowHeight);
                }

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
                    valueFromText: (text, locale) => card._parseThresholdSpin(text, locale, minHeightSpin.value, minHeightRow.minVal, minHeightRow.maxVal)
                    Accessible.name: PlacementI18n.i18n("Minimum window height for animations")
                    onValueModified: {
                        if (card._syncingSpinBoxes)
                            return;
                        if (card.controller && card.controller.values) {
                            card._writingMinHeight = true;
                            try {
                                card.controller.values.minimumWindowHeight = value;
                            } finally {
                                card._writingMinHeight = false;
                            }
                        }
                    }

                    Binding {
                        target: minHeightSpin
                        property: "value"
                        value: card._minimumWindowHeight
                        when: !minHeightSpin.activeFocus
                        restoreMode: Binding.RestoreNone
                    }
                }
            }
        }
    }
}
