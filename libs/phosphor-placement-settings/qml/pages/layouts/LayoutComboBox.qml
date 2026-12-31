// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Reusable combo box for selecting layouts, autotile algorithms, or scrolling
// templates with optional mini zone previews and category/aspect badges.
// Category: 0 = Manual, 1 = Autotile, 2 = Scrolling template.
Style.ComboBox {
    id: root

    readonly property Item _overlay: T.Overlay.overlay

    required property var appSettings
    property string noneText: PlacementI18n.i18n("Default")
    property string currentLayoutId: ""
    property bool showPreview: false
    property bool showNoneOption: true
    property bool showExplicitNoneOption: false
    property string explicitNoneText: PlacementI18n.i18nc("the explicit no-layout choice", "None")
    property string explicitNoneValue: ""
    property int layoutFilter: -1
    property string resolvedDefaultId: {
        if (!appSettings)
            return "";
        if (root.layoutFilter === 1)
            return "autotile:" + appSettings.defaultAutotileAlgorithm;
        if (root.layoutFilter === 2)
            return appSettings.defaultScrollingTemplate;
        return appSettings.defaultLayoutId;
    }

    property bool _rebuildPending: false
    property bool _rebuildScheduled: false

    function findLayoutById(layoutId: string): var {
        if (!appSettings || !appSettings.layouts || !layoutId)
            return null;
        const layouts = appSettings.layouts;
        for (let i = 0; i < layouts.length; ++i) {
            if (layouts[i].id === layoutId)
                return layouts[i];
        }
        return null;
    }

    function getCategory(layout: var, defaultCategory: int): int {
        if (!layout)
            return defaultCategory;
        if (layout.isScrollingTemplate === true)
            return 2;
        if (layout.category !== undefined)
            return Number(layout.category);
        if (layout.isAutotile === true)
            return 1;
        if (layout.isAutotile === false)
            return 0;
        return defaultCategory;
    }

    function _resolveDefaultLayout(): var {
        return findLayoutById(resolvedDefaultId);
    }

    function _previewWindows(layout: var): var {
        const zones = (layout && layout.zones) ? layout.zones : [];
        const out = [];
        for (let i = 0; i < zones.length; ++i) {
            const z = zones[i];
            if (!z)
                continue;
            const g = z.relativeGeometry || ({});
            const x = z.x !== undefined ? Number(z.x) : Number(g.x || 0);
            const y = z.y !== undefined ? Number(z.y) : Number(g.y || 0);
            const w = z.width !== undefined ? Number(z.width) : Number(g.width || 0);
            const h = z.height !== undefined ? Number(z.height) : Number(g.height || 0);
            out.push({
                "x": x,
                "y": y,
                "w": w,
                "h": h,
                "selected": true
            });
        }
        return out;
    }

    function _aspectBadge(layout: var): string {
        const cls = (layout && layout.aspectRatioClass) ? String(layout.aspectRatioClass) : "any";
        if (cls === "standard")
            return "16:9";
        if (cls === "ultrawide")
            return "21:9";
        if (cls === "super-ultrawide")
            return "32:9";
        if (cls === "portrait")
            return "9:16";
        return "";
    }

    function _categoryBadgeText(category: int, layout: var): string {
        if (category === 1)
            return PlacementI18n.i18nc("@label:badge", "Dynamic");
        if (category === 2)
            return PlacementI18n.i18nc("@label:badge", "Template");
        const autoOn = Boolean((layout && layout.autoAssign === true) || (root.appSettings && root.appSettings.autoAssignAllLayouts === true));
        return autoOn ? PlacementI18n.i18nc("@label:badge", "Auto") : PlacementI18n.i18nc("@label:badge", "Manual");
    }

    function _categoryBadgeAccent(category: int, layout: var): bool {
        if (category === 1 || category === 2)
            return true;
        return Boolean((layout && layout.autoAssign === true) || (root.appSettings && root.appSettings.autoAssignAllLayouts === true));
    }

    function _buildItems(): var {
        const items = [];
        if (root.showNoneOption) {
            const defaultLayout = _resolveDefaultLayout();
            const defaultIsNone = root.resolvedDefaultId === "none" || root.resolvedDefaultId === "autotile:none";
            items.push({
                "text": noneText,
                "value": "",
                "layout": defaultLayout,
                "category": root.layoutFilter >= 0 ? root.layoutFilter : getCategory(defaultLayout, -1),
                "isDefaultOption": true,
                "defaultIsNone": defaultIsNone
            });
        }
        if (root.showExplicitNoneOption && root.explicitNoneValue !== "") {
            items.push({
                "text": root.explicitNoneText,
                "value": root.explicitNoneValue,
                "layout": null,
                "category": root.layoutFilter,
                "isDefaultOption": false,
                "defaultIsNone": false
            });
        }
        if (appSettings && appSettings.layouts) {
            const layouts = appSettings.layouts;
            const layoutItems = [];
            for (let i = 0; i < layouts.length; ++i) {
                const layout = layouts[i];
                const cat = getCategory(layout, 0);
                if (root.layoutFilter >= 0 && cat !== root.layoutFilter)
                    continue;
                layoutItems.push({
                    "text": String(layout.displayName || ""),
                    "value": layout.id,
                    "layout": layout,
                    "category": cat,
                    "isDefaultOption": false,
                    "defaultIsNone": false
                });
            }
            layoutItems.sort(function (a, b) {
                if (a.category !== b.category)
                    return a.category - b.category;
                return a.text.localeCompare(b.text, undefined, {
                    "sensitivity": "base"
                });
            });
            for (let i = 0; i < layoutItems.length; ++i)
                items.push(layoutItems[i]);
        }
        return items;
    }

    function _zonesFingerprint(layout: var): string {
        const zones = (layout && layout.zones) || [];
        let fp = "";
        for (let i = 0; i < zones.length; ++i) {
            const z = zones[i];
            const g = z.relativeGeometry || ({});
            const x = z.x !== undefined ? z.x : (g.x || 0);
            const y = z.y !== undefined ? z.y : (g.y || 0);
            const w = z.width !== undefined ? z.width : (g.width || 0);
            const h = z.height !== undefined ? z.height : (g.height || 0);
            fp += Math.round(x * 1000) + "," + Math.round(y * 1000) + "," + Math.round(w * 1000) + "," + Math.round(h * 1000) + ";";
        }
        return fp;
    }

    function _modelMatchesItems(newItems: var): bool {
        if (!model || model.length !== newItems.length)
            return false;
        for (let i = 0; i < model.length; ++i) {
            const old = model[i];
            const nw = newItems[i];
            if (old.value !== nw.value)
                return false;
            if (old.text !== nw.text)
                return false;
            if (old.category !== nw.category)
                return false;
            if ((old.layout && old.layout.autoAssign === true) !== (nw.layout && nw.layout.autoAssign === true))
                return false;
            if ((old.layout && old.layout.aspectRatioClass) !== (nw.layout && nw.layout.aspectRatioClass))
                return false;
            if ((old.layout && old.layout.zoneCount) !== (nw.layout && nw.layout.zoneCount))
                return false;
            if (root.showPreview && _zonesFingerprint(old.layout) !== _zonesFingerprint(nw.layout))
                return false;
            if (old.isDefaultOption && ((old.layout ? old.layout.id : "") !== (nw.layout ? nw.layout.id : "")))
                return false;
            if (old.isDefaultOption && (old.defaultIsNone === true) !== (nw.defaultIsNone === true))
                return false;
        }
        return true;
    }

    function rebuildModel(): void {
        if (!_rebuildScheduled) {
            _rebuildScheduled = true;
            Qt.callLater(_doRebuild);
        }
    }

    function _doRebuild(): void {
        if (typeof _buildItems !== "function")
            return;
        _rebuildScheduled = false;
        const items = _buildItems();
        if (_modelMatchesItems(items)) {
            updateSelection();
            return;
        }
        if (popup && popup.visible) {
            _rebuildPending = true;
            return;
        }
        model = items;
        updateSelection();
    }

    function updateSelection(): void {
        if (typeof _buildItems !== "function")
            return;
        if (currentLayoutId && currentLayoutId !== "") {
            for (let i = 0; i < model.length; ++i) {
                if (model[i].value === currentLayoutId) {
                    currentIndex = i;
                    return;
                }
            }
            currentIndex = -1;
            return;
        }
        currentIndex = showNoneOption ? 0 : -1;
    }

    function clearSelection(): void {
        currentIndex = showNoneOption ? 0 : -1;
    }

    Accessible.name: PlacementI18n.i18n("Layout selection")
    textRole: "text"
    valueRole: "value"
    model: []
    onResolvedDefaultIdChanged: rebuildModel()
    onNoneTextChanged: rebuildModel()
    onShowNoneOptionChanged: rebuildModel()
    onShowExplicitNoneOptionChanged: rebuildModel()
    onExplicitNoneTextChanged: rebuildModel()
    onExplicitNoneValueChanged: rebuildModel()
    onShowPreviewChanged: rebuildModel()
    onLayoutFilterChanged: {
        _rebuildScheduled = false;
        const items = _buildItems();
        if (_modelMatchesItems(items)) {
            Qt.callLater(updateSelection);
            return;
        }
        if (popup && popup.visible) {
            _rebuildPending = true;
            return;
        }
        model = items;
        Qt.callLater(updateSelection);
    }
    onCurrentLayoutIdChanged: updateSelection()
    onModelChanged: {
        if (!popup || !popup.visible)
            updateSelection();
    }
    Component.onCompleted: _doRebuild()

    Connections {
        target: root.appSettings ?? null

        function onLayoutsChanged() {
            root.rebuildModel();
        }
    }

    // Outside-click closer when the popup is reparented into Overlay.overlay.
    Loader {
        active: pop.opened
        sourceComponent: catcherComponent
    }

    Component {
        id: catcherComponent

        Item {
            id: catcher

            z: 999998
            Component.onCompleted: {
                const ovr = root._overlay;
                if (ovr) {
                    parent = ovr;
                    anchors.fill = ovr;
                }
            }

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
                onPressed: mouse => {
                    const rootPos = root.mapToItem(catcher, 0, 0);
                    const onCombo = mouse.x >= rootPos.x && mouse.y >= rootPos.y && mouse.x < rootPos.x + root.width && mouse.y < rootPos.y + root.height;
                    pop.close();
                    mouse.accepted = onCombo;
                }
            }
        }
    }

    popup: T.Popup {
        id: pop

        popupType: T.Popup.Item
        parent: root._overlay ?? root
        z: 999999
        modal: false
        dim: false
        closePolicy: root._overlay ? T.Popup.CloseOnEscape : (T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside)
        x: 0
        y: 0
        width: parent ? Math.max(0, Math.min(Math.max(root.width, 300), parent.width - 2 * Metrics.space8)) : Math.max(root.width, 300)
        height: Math.min(contentItem.implicitHeight + topPadding + bottomPadding, (root.Window.window ? root.Window.window.height : 480) - topMargin - bottomMargin)
        margins: Metrics.space8
        leftMargin: Metrics.space8
        rightMargin: Metrics.space8
        topMargin: Metrics.space8
        bottomMargin: Metrics.space8
        padding: Metrics.space4
        enter: Transition {}
        exit: Transition {}

        onVisibleChanged: PlacementWindow.holdHistoryInput(root, pop, visible)
        onAboutToShow: {
            if (parent) {
                const posBelow = root.mapToItem(parent, 0, root.height + Metrics.space4);
                const posAbove = root.mapToItem(parent, 0, 0);
                const maxX = Math.max(Metrics.space8, parent.width - width - Metrics.space8);
                x = Math.max(Metrics.space8, Math.min(posBelow.x, maxX));
                const maxH = Math.max(0, parent.height - 2 * Metrics.space8);
                const rowH = root.showPreview ? 64 : Metrics.listRowHeight;
                const estH = Math.min(root.count * rowH + topPadding + bottomPadding, maxH);
                const spaceBelow = parent.height - posBelow.y - Metrics.space8;
                const spaceAbove = posAbove.y - Metrics.space4 - Metrics.space8;
                let nextY = posBelow.y;
                if (estH > spaceBelow && spaceAbove > spaceBelow)
                    nextY = posAbove.y - Metrics.space4 - estH;
                y = Math.max(Metrics.space8, Math.min(nextY, Math.max(Metrics.space8, parent.height - estH - Metrics.space8)));
            }
        }
        onClosed: {
            if (root._rebuildPending) {
                root._rebuildPending = false;
                root.rebuildModel();
            }
        }
        Component.onDestruction: PlacementWindow.holdHistoryInput(root, pop, false)

        contentItem: ListView {
            id: popupList

            clip: true
            implicitHeight: contentHeight
            model: pop.visible ? root.delegateModel : null
            currentIndex: root.highlightedIndex
            highlightMoveDuration: 0

            Style.ScrollBar.vertical: Style.ScrollBar {
                policy: T.ScrollBar.AsNeeded
            }
        }

        background: Rectangle {
            radius: Metrics.radiusCard
            color: Theme.surface
            border.width: Metrics.lineWidth
            border.color: Theme.line
        }
    }

    delegate: T.ItemDelegate {
        id: comboDelegate

        required property var modelData
        required property int index
        readonly property bool hasLayout: modelData.layout != null
        readonly property bool isDefaultOption: modelData.isDefaultOption === true
        readonly property bool isCurrentSelection: root.currentIndex === index
        readonly property string aspectBadge: hasLayout ? root._aspectBadge(modelData.layout) : ""
        readonly property string subtitleText: {
            if (isDefaultOption && !hasLayout && modelData.defaultIsNone === true) {
                if (root.layoutFilter === 2)
                    return PlacementI18n.i18n("No template");
                if (root.layoutFilter === 1)
                    return PlacementI18n.i18n("No algorithm");
                return PlacementI18n.i18n("No layout");
            }
            if (isDefaultOption && !hasLayout) {
                if (root.layoutFilter === 2)
                    return PlacementI18n.i18n("No template assigned");
                if (root.layoutFilter === 1)
                    return PlacementI18n.i18n("No algorithm assigned");
                return PlacementI18n.i18n("No layout assigned");
            }
            if (!hasLayout && root.explicitNoneValue !== "" && modelData.value === root.explicitNoneValue) {
                if (root.layoutFilter === 2)
                    return PlacementI18n.i18n("No template");
                if (root.layoutFilter === 1)
                    return PlacementI18n.i18n("No algorithm");
                return PlacementI18n.i18n("No layout");
            }
            if (!hasLayout)
                return PlacementI18n.i18n("No default configured");

            const count = Number((modelData.layout && modelData.layout.zoneCount) || 0);
            const isTemplate = root.getCategory(modelData.layout, modelData.category) === 2;
            const countText = isTemplate ? (count === 1 ? PlacementI18n.i18n("1 width") : PlacementI18n.i18n("%1 widths", count)) : (count === 1 ? PlacementI18n.i18n("1 zone") : PlacementI18n.i18n("%1 zones", count));
            if (isDefaultOption) {
                const layoutName = (modelData.layout && modelData.layout.displayName) || "";
                return PlacementI18n.i18n("→ %1 (%2)", layoutName, countText);
            }
            return countText;
        }

        objectName: "layoutComboItem_" + index
        Accessible.name: modelData.text || ""
        Accessible.description: subtitleText
        width: popupList.width - (popupList.Style.ScrollBar.vertical && popupList.Style.ScrollBar.vertical.visible ? popupList.Style.ScrollBar.vertical.width : 0)
        implicitHeight: root.showPreview ? 64 : Metrics.listRowHeight
        padding: Metrics.space8
        highlighted: root.highlightedIndex === index

        background: Rectangle {
            radius: Metrics.radiusControl
            color: comboDelegate.highlighted ? Theme.selected : (comboDelegate.hovered ? Theme.hover : "transparent")

            Behavior on color {
                Tint {}
            }
        }

        contentItem: Item {
            implicitHeight: root.showPreview ? 48 : Metrics.lineRow

            Icon {
                id: checkMark

                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: Metrics.iconSmall
                height: Metrics.iconSmall
                name: "check"
                size: Metrics.iconSmall
                color: Theme.accent
                opacity: comboDelegate.isCurrentSelection ? 1 : 0
            }

            // Mini preview well (when showPreview is enabled).
            Rectangle {
                id: miniPreview

                anchors.left: checkMark.right
                anchors.leftMargin: Metrics.space8
                anchors.verticalCenter: parent.verticalCenter
                width: root.showPreview ? 72 : 0
                height: root.showPreview ? 44 : 0
                visible: root.showPreview
                radius: Metrics.radiusInner
                color: Theme.desktop
                border.color: comboDelegate.highlighted ? Theme.accent : Theme.line
                border.width: comboDelegate.highlighted ? Metrics.focusWidth : Metrics.lineWidth

                Loader {
                    anchors.fill: parent
                    anchors.margins: Metrics.space2
                    active: pop.visible && root.showPreview && comboDelegate.hasLayout && width > 0 && height > 0

                    sourceComponent: LayoutPreview {
                        anchors.fill: parent
                        windows: root._previewWindows(comboDelegate.modelData.layout)
                        gap: 1
                        windowColor: Theme.field
                    }
                }

                Icon {
                    anchors.centerIn: parent
                    visible: !comboDelegate.hasLayout
                    name: "close"
                    size: Metrics.iconSmall
                    color: Theme.muted
                    opacity: comboDelegate.highlighted ? 0.7 : 0.45
                }
            }

            Column {
                anchors.left: root.showPreview ? miniPreview.right : checkMark.right
                anchors.leftMargin: Metrics.space8
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: Metrics.space2

                Item {
                    width: parent.width
                    height: Math.max(entryTitle.implicitHeight, badgesRow.implicitHeight)

                    Text {
                        id: entryTitle

                        anchors.left: parent.left
                        anchors.right: badgesRow.visible ? badgesRow.left : parent.right
                        anchors.rightMargin: badgesRow.visible ? Metrics.space6 : 0
                        anchors.verticalCenter: parent.verticalCenter
                        text: String(comboDelegate.modelData.text || "")
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: Theme.text
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textBody
                        font.weight: (comboDelegate.highlighted || comboDelegate.isCurrentSelection) ? Metrics.weightStrong : Metrics.weightBody
                    }

                    Row {
                        id: badgesRow

                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Metrics.space4
                        visible: catChip.visible || arChip.visible

                        Chip {
                            id: catChip

                            anchors.verticalCenter: parent.verticalCenter
                            visible: comboDelegate.hasLayout && comboDelegate.modelData.category >= 0
                            text: root._categoryBadgeText(comboDelegate.modelData.category, comboDelegate.modelData.layout)
                            tone: root._categoryBadgeAccent(comboDelegate.modelData.category, comboDelegate.modelData.layout) ? "accent" : "neutral"
                        }

                        Chip {
                            id: arChip

                            anchors.verticalCenter: parent.verticalCenter
                            visible: comboDelegate.aspectBadge !== ""
                            text: comboDelegate.aspectBadge
                            tone: "neutral"
                        }
                    }
                }

                Text {
                    width: parent.width
                    visible: root.showPreview
                    text: comboDelegate.subtitleText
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
