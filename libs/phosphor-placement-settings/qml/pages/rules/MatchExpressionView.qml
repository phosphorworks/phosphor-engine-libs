// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings
import "../../js/MatchWireValue.js" as MatchWireValue

/**
 * @brief Read-only match-expression preview backed by `TreeView` over a
 *        `MatchExpressionTreeModel`.
 *
 * Composite groups (`all` / `any` / `none`) render as theme-aware pills;
 * leaves render as `[bullet] Field OP [value-pill]`. The tree is
 * fully-expanded on every load (this is a peek view, not interactive
 * editing), so the user always sees the full match without per-node
 * expand/collapse interaction. Editing happens through the row's edit
 * button, which opens `RuleEditorSheet`.
 */
ColumnLayout {
    id: root

    /// The RuleController. It supplies the wire→label tables for fields and
    /// operators, and the zone options a Zone leaf's label comes from.
    /// Threaded down from `RulesPage`.
    required property var controller
    /// Cached `controller.matchFields()` table.
    required property var matchFieldOptions
    /// The match-expression sub-tree to render: `{ field, op, value }` or
    /// `{ all | any | none: [...] }`. Re-assigning this rebuilds the
    /// backing model and re-expands the tree.
    required property var matchJson
    /// Composite app-settings surface threaded down from `RulesPage`.
    /// Optional. When null, lookup leaves fall back to the raw wire value.
    property var appSettings: null

    /// Wire→label resolver for a field. Returns the wire string unchanged
    /// when the field is unknown.
    function _fieldLabel(wire: string): string {
        for (let i = 0; i < root.matchFieldOptions.length; ++i) {
            if (root.matchFieldOptions[i].wire === wire)
                return root.matchFieldOptions[i].label;
        }
        return wire;
    }

    /// Wire→Field-enum-int helper for `_opLabel`.
    function _fieldEnum(wire: string): int {
        for (let i = 0; i < root.matchFieldOptions.length; ++i) {
            if (root.matchFieldOptions[i].wire === wire)
                return root.matchFieldOptions[i].value;
        }
        return -1;
    }

    /// Wire→label resolver for an operator, scoped to the leaf's field.
    function _opLabel(fieldWire: string, opWire: string): string {
        const fieldValue = root._fieldEnum(fieldWire);
        if (fieldValue < 0)
            return opWire;

        const ops = root.controller.operatorsForField(fieldValue);
        for (let i = 0; i < ops.length; ++i) {
            if (ops[i].wire === opWire)
                return ops[i].label;
        }
        return opWire;
    }

    /// Wire→valueKind helper for `_valueLabel`.
    function _valueKind(wire: string): string {
        for (let i = 0; i < root.matchFieldOptions.length; ++i) {
            if (root.matchFieldOptions[i].wire === wire)
                return root.matchFieldOptions[i].valueKind || "string";
        }
        return "string";
    }

    /// Localize a leaf's value for display, mirroring `MatchLeafEditor`'s
    /// per-kind editors so the read-only preview agrees with the editor.
    function _valueLabel(value: var, fieldWire: string, opWire: string): string {
        if (value === undefined || value === null)
            return "";

        const kind = root._valueKind(fieldWire);
        if (kind === "bool")
            return value === true || value === "true" ? PlacementI18n.i18n("On") : PlacementI18n.i18n("Off");

        if (kind === "screen" && root.appSettings) {
            const screens = root.appSettings.screens;
            if (screens) {
                for (let i = 0; i < screens.length; ++i) {
                    if (MatchWireValue.same(screens[i].name, value)) {
                        const label = screens[i].displayLabel || String(value);
                        if (screens[i].isPrimary)
                            return PlacementI18n.i18nc("monitor name, then the primary-monitor marker", "%1 · %2", label, PlacementI18n.i18n("Primary"));

                        return label;
                    }
                }
            }
        }
        if (kind === "activity" && root.appSettings) {
            const activities = root.appSettings.activities;
            if (activities) {
                for (let j = 0; j < activities.length; ++j) {
                    if (MatchWireValue.same(activities[j].id, value))
                        return activities[j].name || String(value);
                }
            }
        }
        if (kind === "layout" && root.appSettings) {
            const layouts = root.appSettings.activeLayoutMatchOptions;
            if (layouts) {
                for (let L = 0; L < layouts.length; ++L) {
                    if (MatchWireValue.same(layouts[L].id, value))
                        return layouts[L].displayName || String(value);
                }
            }
        }
        if (kind === "zone" && root.controller) {
            const zones = root.controller.zoneMatchOptions;
            if (zones) {
                for (let Z = 0; Z < zones.length; ++Z) {
                    if (MatchWireValue.same(zones[Z].id, value))
                        return zones[Z].displayName || String(value);
                }
            }
        }
        if (kind === "windowType") {
            for (let k = 0; k < root.matchFieldOptions.length; ++k) {
                const entry = root.matchFieldOptions[k];
                if (entry.wire !== fieldWire)
                    continue;
                const opts = entry.options || [];
                for (let o = 0; o < opts.length; ++o) {
                    if (MatchWireValue.same(opts[o].value, value))
                        return opts[o].label || String(value);
                }
                break;
            }
        }
        if (kind === "mode" || kind === "orientation" || kind === "aspectRatio" || kind === "colorScheme") {
            for (let m = 0; m < root.matchFieldOptions.length; ++m) {
                const modeEntry = root.matchFieldOptions[m];
                if (modeEntry.wire !== fieldWire)
                    continue;
                const modeOpts = modeEntry.options || [];
                for (let mo = 0; mo < modeOpts.length; ++mo) {
                    if (MatchWireValue.same(modeOpts[mo].value, value))
                        return modeOpts[mo].label || String(value);
                }
                break;
            }
        }
        if (kind === "virtualDesktop" && opWire === "equals" && root.appSettings) {
            const names = root.appSettings.virtualDesktopNames || [];
            const idx = parseInt(value, 10) - 1;
            if (idx >= 0 && idx < names.length && names[idx])
                return names[idx];
        }
        if (fieldWire === "pid")
            return String(value);

        if ((kind === "number" || kind === "virtualDesktop") && value !== "" && isFinite(Number(value))) {
            const number = Number(value).toLocaleString(Qt.locale(), "f", 0);
            if (fieldWire === "screenWidth" || fieldWire === "screenHeight")
                return PlacementI18n.i18nc("a screen size in pixels, such as 2,560 px", "%1 px", number);

            return number;
        }
        return String(value);
    }

    spacing: 0

    TreeView {
        id: tree

        Layout.fillWidth: true
        Layout.preferredHeight: tree.contentHeight
        interactive: false
        clip: false
        boundsBehavior: Flickable.StopAtBounds
        Component.onCompleted: {
            tree.expandRecursively(0, -1);
        }

        Connections {
            function onMatchJsonChanged() {
                Qt.callLater(function () {
                    tree.expandRecursively(0, -1);
                });
            }

            target: treeModel
        }

        model: MatchExpressionTreeModel {
            id: treeModel

            matchJson: root.matchJson
        }

        delegate: Item {
            id: delegate

            required property string kind
            required property string fieldWire
            required property string opWire
            required property var value
            required property bool isLastChild
            required property int depth
            required property var ancestorIsLastChild
            required property bool hasChildrenRow

            readonly property int _effectiveDepth: delegate.depth + 1
            readonly property var _effectiveAncestors: [true].concat(Array.from(delegate.ancestorIsLastChild || []))
            readonly property real _indentStep: Metrics.space24
            readonly property color _guideColor: Theme.tint(Theme.muted, 0.4)
            readonly property int _guideThickness: 2

            objectName: "matchViewDelegate"
            implicitWidth: tree.width
            implicitHeight: contentRow.implicitHeight + Metrics.space16

            on_GuideColorChanged: treeCanvas.requestPaint()

            Canvas {
                id: treeCanvas

                anchors.fill: parent
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                onPaint: {
                    const ctx = getContext("2d");
                    ctx.reset();
                    ctx.strokeStyle = delegate._guideColor;
                    ctx.lineWidth = delegate._guideThickness;
                    ctx.lineCap = "butt";
                    const indentStep = delegate._indentStep;
                    const smallSpacing = Metrics.space4;
                    const depth = delegate._effectiveDepth;
                    const anc = delegate._effectiveAncestors;
                    const rowMid = Math.round(height / 2) + 0.5;
                    const contentLeft = depth * indentStep + smallSpacing;
                    for (let a = 0; a < depth; ++a) {
                        const x = Math.round(a * indentStep + indentStep / 2) + 0.5;
                        const isImmediateParent = (a === depth - 1);
                        const currentIsLast = anc[a] === true;
                        if (isImmediateParent || !currentIsLast) {
                            ctx.beginPath();
                            ctx.moveTo(x, 0);
                            ctx.lineTo(x, (isImmediateParent && currentIsLast) ? rowMid : height);
                            ctx.stroke();
                        }
                        if (isImmediateParent) {
                            ctx.beginPath();
                            ctx.moveTo(x, rowMid);
                            ctx.lineTo(contentLeft, rowMid);
                            ctx.stroke();
                        }
                    }
                    if (delegate.hasChildrenRow) {
                        const childX = Math.round(depth * indentStep + indentStep / 2) + 0.5;
                        const pillBottom = Math.round(rowMid + contentRow.height / 2) + 0.5;
                        ctx.beginPath();
                        ctx.moveTo(childX, pillBottom);
                        ctx.lineTo(childX, height);
                        ctx.stroke();
                    }
                }

                Connections {
                    function onDepthChanged() {
                        treeCanvas.requestPaint();
                    }

                    function onAncestorIsLastChildChanged() {
                        treeCanvas.requestPaint();
                    }

                    function onHasChildrenRowChanged() {
                        treeCanvas.requestPaint();
                    }

                    target: delegate
                }

                Connections {
                    function onHeightChanged() {
                        treeCanvas.requestPaint();
                    }

                    target: contentRow
                }
            }

            RowLayout {
                id: contentRow

                anchors.left: parent.left
                anchors.leftMargin: delegate._effectiveDepth * delegate._indentStep + Metrics.space4
                anchors.right: parent.right
                anchors.rightMargin: Metrics.space8
                anchors.verticalCenter: parent.verticalCenter
                spacing: Metrics.space4

                Loader {
                    active: delegate.kind !== "leaf"
                    visible: active
                    Layout.alignment: Qt.AlignVCenter
                    sourceComponent: groupPill
                }

                Loader {
                    active: delegate.kind === "leaf"
                    visible: active
                    Layout.alignment: Qt.AlignVCenter
                    Layout.fillWidth: true
                    Layout.maximumWidth: item ? Math.ceil(item.implicitWidth) : 0
                    sourceComponent: leafRow
                }

                Item {
                    Layout.fillWidth: true
                }
            }

            Component {
                id: groupPill

                Rectangle {
                    implicitWidth: groupLabel.implicitWidth + Metrics.space16
                    implicitHeight: groupLabel.implicitHeight + Metrics.space8
                    radius: implicitHeight / 2
                    color: Theme.tint(Theme.accent, 0.18)
                    border.width: Metrics.lineWidth
                    border.color: Theme.tint(Theme.accent, 0.4)

                    Text {
                        id: groupLabel

                        anchors.centerIn: parent
                        text: delegate.kind === "all" ? PlacementI18n.i18nc("Match-tree group where every child must match", "ALL of") : delegate.kind === "any" ? PlacementI18n.i18nc("Match-tree group where at least one child must match", "ANY of") : PlacementI18n.i18nc("Match-tree group where no child may match", "NONE of")
                        textFormat: Text.PlainText
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textCaption
                        font.weight: Metrics.weightStrong
                        color: Theme.text
                    }
                }
            }

            Component {
                id: leafRow

                RowLayout {
                    spacing: Metrics.space12

                    Rectangle {
                        Layout.alignment: Qt.AlignVCenter
                        implicitWidth: 7
                        implicitHeight: 7
                        radius: width / 2
                        color: Theme.accent
                    }

                    Text {
                        Layout.alignment: Qt.AlignVCenter
                        Layout.minimumWidth: Math.max(72, 216 - delegate._effectiveDepth * delegate._indentStep)
                        text: root._fieldLabel(delegate.fieldWire)
                        textFormat: Text.PlainText
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textBody
                        font.weight: Metrics.weightStrong
                        color: Theme.text
                    }

                    Text {
                        Layout.alignment: Qt.AlignVCenter
                        Layout.minimumWidth: 132
                        text: root._opLabel(delegate.fieldWire, delegate.opWire)
                        textFormat: Text.PlainText
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textCaption
                        font.weight: Metrics.weightBody
                        font.capitalization: Font.AllUppercase
                        color: Theme.muted
                    }

                    Rectangle {
                        Layout.alignment: Qt.AlignVCenter
                        implicitWidth: Math.ceil(valueLabel.implicitWidth) + Metrics.space16
                        implicitHeight: valueLabel.implicitHeight + Metrics.space6
                        Layout.fillWidth: true
                        Layout.minimumWidth: Math.min(implicitWidth, 48)
                        Layout.maximumWidth: Math.min(implicitWidth, 340)
                        radius: Metrics.radiusInner
                        color: Theme.field
                        border.width: Metrics.lineWidth
                        border.color: Theme.line

                        Text {
                            id: valueLabel

                            anchors.centerIn: parent
                            width: Math.min(implicitWidth, Math.max(0, parent.width - Metrics.space16))
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                            text: root._valueLabel(delegate.value, delegate.fieldWire, delegate.opWire)
                            font.family: Metrics.fontUi
                            font.pixelSize: Metrics.textBody
                            font.weight: Metrics.weightBody
                            color: Theme.text

                            HoverHandler {
                                id: valueHover
                            }

                            Style.ToolTip {
                                text: valueLabel.text
                                visible: valueLabel.visible && valueHover.hovered && valueLabel.truncated
                                delay: 500
                            }
                        }
                    }
                }
            }
        }
    }
}
