// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import "../js/SearchAnchorHelpers.js" as SearchAnchors
import QtQuick
import Phosphor.Design
import Phosphor.Settings as Settings
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief The Global animation defaults section: the enable toggle plus the
 * shared AnimationProfileEditor wired to the Settings-driven Global profile
 * (animationEasingCurve / animationDuration).
 *
 * Hosted by BOTH the advanced Animations -> General page and the simple-mode
 * Animations page, so the spring encode/parse round-trip and the
 * seed/commit guards exist once. Consumers append their own rows below the
 * editor as default children (the General page's sequencing and stagger
 * rows); the simple page passes none.
 */
SettingSection {
    id: card

    /// The ISettings object holding the global animation profile.
    required property QtObject cardSettings
    /// The ConfigPage of the host page. Its data has the switch of the
    /// animations at the anchor of this card (animationsGeneralPageEntries()),
    /// and its `shaders` part is the animations controller of the editor.
    required property QtObject controller
    /// Whether the section header displays a collapse toggle.
    property bool collapsible: false
    property bool expanded: true
    /// Extra rows appended below the timing editor.
    default property alias extraContent: extraColumn.children

    readonly property string searchAnchor: "globalAnimationDefaults"
    readonly property string _springPrefix: "spring:"
    readonly property bool _isSpring: card._isSpringCurve(card.cardSettings.animationEasingCurve)
    readonly property int _currentTimingMode: _isSpring ? CurvePresets.timingModeSpring : CurvePresets.timingModeEasing

    property int _rev: 0
    property QtObject _anchorHost: null
    property string _lastEasingCurve: CurvePresets.defaultEasingCurve
    property real _lastSpringOmega: CurvePresets.defaultSpringOmega
    property real _lastSpringZeta: CurvePresets.defaultSpringZeta
    property bool _committingEditor: false

    readonly property bool toggleChecked: {
        void card._rev;
        return Boolean(card.controller && card.controller.values ? card.controller.values.globalAnimationDefaults : true);
    }

    function _isSpringCurve(curveStr: var): bool {
        return typeof curveStr === "string" && curveStr.indexOf(card._springPrefix) === 0;
    }

    function _syncCachedValues(): void {
        const c = card.cardSettings.animationEasingCurve;
        if (typeof c !== "string")
            return;
        if (card._isSpringCurve(c)) {
            const s = CurvePresets.parseSpring(c);
            card._lastSpringOmega = s.omega;
            card._lastSpringZeta = s.zeta;
        } else if (c.length > 0) {
            card._lastEasingCurve = c;
        }
    }

    function _seedEditor(): void {
        editor.timingMode = card._currentTimingMode;
        editor.easingCurve = card._lastEasingCurve;
        editor.springOmega = card._lastSpringOmega;
        editor.springZeta = card._lastSpringZeta;
        editor.duration = card.cardSettings.animationDuration;
    }

    function _writeSpring(omega: real, zeta: real): void {
        const omegaRounded = parseFloat(omega.toFixed(2));
        const zetaRounded = parseFloat(zeta.toFixed(2));
        const encoded = card._springPrefix + omegaRounded + "," + zetaRounded;
        if (card.cardSettings.animationEasingCurve === encoded)
            return;
        card._lastSpringOmega = omegaRounded;
        card._lastSpringZeta = zetaRounded;
        card.cardSettings.animationEasingCurve = encoded;
    }

    function _writeEasing(curveStr: string): void {
        if (card.cardSettings.animationEasingCurve === curveStr)
            return;
        card._lastEasingCurve = curveStr;
        card.cardSettings.animationEasingCurve = curveStr;
    }

    function _commitEditor(): void {
        card._committingEditor = true;
        try {
            if (editor.timingMode === CurvePresets.timingModeSpring)
                card._writeSpring(editor.springOmega, editor.springZeta);
            else
                card._writeEasing(editor.easingCurve);
            if (card.cardSettings.animationDuration !== editor.duration)
                card.cardSettings.animationDuration = editor.duration;
        } finally {
            card._committingEditor = false;
        }
    }

    function _registerAnchor(): void {
        if (card._anchorHost)
            return;
        const host = SearchAnchors.pageFor(card);
        if (!host)
            return;
        card._anchorHost = host;
        host.registerSearchAnchor(card.searchAnchor, card);
    }

    function _unregisterAnchor(): void {
        const host = card._anchorHost;
        if (!host)
            return;
        card._anchorHost = null;
        SearchAnchors.unregisterAnchor(host, card.searchAnchor, card);
    }

    objectName: "sectionGlobalAnimationDefaults"
    width: parent ? parent.width : 0
    text: PlacementI18n.i18n("Global animation defaults")
    active: card.toggleChecked

    Component.onCompleted: {
        card._syncCachedValues();
        card._seedEditor();
        card._registerAnchor();
        if (!card._anchorHost)
            Qt.callLater(card._registerAnchor);
    }
    Component.onDestruction: card._unregisterAnchor()

    Connections {
        target: card.controller

        function onChanged() {
            card._rev = card._rev + 1;
        }
    }

    Connections {
        target: card.cardSettings

        function onAnimationEasingCurveChanged() {
            card._syncCachedValues();
            if (!card._committingEditor)
                card._seedEditor();
        }

        function onAnimationDurationChanged() {
            if (!card._committingEditor)
                card._seedEditor();
        }
    }

    trailing: Row {
        spacing: Metrics.space8

        Style.Switch {
            id: globalEnableSwitch

            objectName: "globalAnimationDefaultsSwitch"
            anchors.verticalCenter: parent.verticalCenter
            Accessible.name: PlacementI18n.i18n("Enable global animations")
            onToggled: {
                if (card.controller && card.controller.values)
                    card.controller.values.globalAnimationDefaults = checked;
            }

            Binding {
                target: globalEnableSwitch
                property: "checked"
                value: card.toggleChecked
                restoreMode: Binding.RestoreNone
            }
        }

        IconButton {
            objectName: "globalDefaultsCollapseButton"
            anchors.verticalCenter: parent.verticalCenter
            visible: card.collapsible
            width: visible ? implicitWidth : 0
            iconName: card.expanded ? "chevronDown" : "chevronRight"
            text: card.expanded ? PlacementI18n.i18n("Collapse") : PlacementI18n.i18n("Expand")
            onClicked: card.expanded = !card.expanded
        }
    }

    SettingGroup {
        width: parent.width
        visible: card.expanded

        AnimationProfileEditor {
            id: editor

            objectName: "globalAnimationProfileEditor"
            width: parent.width
            animations: card.controller.parts.shaders
            enabled: card.toggleChecked
            curveUnset: {
                const curve = String(card.cardSettings.animationEasingCurve);
                return !Settings.Curves.isSpring(curve) && !Settings.Curves.isEasing(curve);
            }
            shaderLegSupported: false
            shaderPresetBridge: null
            shaderSupportsPresets: false
            shaderOwnParams: ({})
            eventLabel: PlacementI18n.i18n("Global animation defaults")
            onValueChanged: card._commitEditor()
        }

        Rectangle {
            width: parent.width
            height: Metrics.lineWidth
            color: Theme.line
            visible: extraColumn.children.length > 0
        }

        Column {
            id: extraColumn

            width: parent.width
            spacing: 0
            visible: extraColumn.children.length > 0
        }
    }
}
