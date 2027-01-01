// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import "../../js/SearchAnchorHelpers.js" as SearchAnchors
import QtQuick
import Phosphor.Design
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings

/**
 * Viewport-virtualized column of AnimationEventCards.
 *
 * Designed to live either inside a standalone AnimationEventCardList or as the
 * body of a tab pane inside a shared outer SettingsFlickable. Only cards whose
 * slot intersects the visible viewport (plus a build-ahead buffer) while
 * `tabActive` is true are instantiated; each Loader latches active once built
 * so transient UI state is never dropped on scroll or tab switch.
 */
Column {
    id: col

    required property QtObject controller
    property PhosphorControl.ApplicationController settingsApp: null

    /// Ordered list of `{ eventPath: string, eventLabel: string,
    /// isParentNode: bool, mirrorPaths?: [string],
    /// extraComponent?: Component, extraAnchors?: [string] }`.
    property var eventModel: []
    /// `eventLabel` by `eventPath`, so a card can name an ancestor card here.
    readonly property var _eventLabels: {
        const labels = {};
        if (Array.isArray(col.eventModel)) {
            for (const entry of col.eventModel)
                labels[entry.eventPath] = entry.eventLabel;
        }
        return labels;
    }
    /// Optional orientation banner rendered above the cards. Empty = none.
    property string headerText: ""
    /// Optional Component instantiated above the event cards (below headerText).
    property Component headerComponent: null
    /// Forwarded to every card: hide the timing-mode machinery, keeping
    /// duration + shader + parameters (the simple-mode card shape).
    property bool simpleTiming: false
    /// Outer SettingsFlickable hosting search anchors and viewport geometry.
    /// Falls back to walking parents when omitted.
    property QtObject anchorHost: null
    /// True while this card list is the active tab (or standalone page).
    property bool tabActive: true

    property QtObject _foundHost: null
    property bool _layoutReady: false
    readonly property QtObject _scroller: col.anchorHost || col._foundHost

    function _activateTabLayout(): void {
        if (!col || !col.tabActive || !col.visible)
            return;
        col.forceLayout();
        col._layoutReady = true;
        for (let i = 0; i < cardRepeater.count; ++i) {
            const loader = cardRepeater.itemAt(i);
            if (loader)
                loader._checkInView();
        }
    }

    // Build-ahead margin above/below the visible viewport so a card is
    // built slightly before it scrolls into view.
    readonly property real buildBuffer: Metrics.lineBody * 20
    // Placeholder height reserved by a not-yet-built card so contentHeight
    // stays close to an expanded non-shader AnimationEventCard until the real
    // card materializes.
    readonly property real placeholderHeight: Metrics.lineBody * 18

    width: parent ? parent.width : 0
    spacing: Metrics.gapSection

    Component.onCompleted: {
        if (!col.anchorHost)
            col._foundHost = SearchAnchors.pageFor(col);
        if (col.tabActive)
            Qt.callLater(col._activateTabLayout);
    }
    onVisibleChanged: {
        if (col.visible && col.tabActive && !col._layoutReady)
            Qt.callLater(col._activateTabLayout);
    }
    onTabActiveChanged: {
        col._layoutReady = false;
        if (col.tabActive)
            Qt.callLater(col._activateTabLayout);
    }

    InlineMessage {
        objectName: "pageHeaderBanner"
        width: parent.width
        kind: "info"
        visible: col.headerText.length > 0
        text: col.headerText
    }

    Loader {
        id: headerLoader

        objectName: "pageHeaderLoader"
        width: parent.width
        active: col.headerComponent !== null
        visible: active
        sourceComponent: col.headerComponent
    }

    Repeater {
        id: cardRepeater

        model: col.eventModel

        Loader {
            id: cardLoader

            required property var modelData

            // Latch: once the card has entered the viewport it stays built.
            // A card with extraComponent (such as an ExtensionSlot) builds at
            // once so extension rows register their search anchors immediately.
            property bool _everInView: !!cardLoader.modelData.extraComponent

            readonly property string searchAnchor: cardLoader.modelData.eventPath || ""
            readonly property bool searchable: cardLoader.modelData.isParentNode !== true && cardLoader.searchAnchor.length > 0
            readonly property var extraAnchors: cardLoader.modelData.extraAnchors || []

            property Item _registeredAnchorItem: null
            property QtObject _anchorHost: null

            objectName: "eventCardLoader_" + cardLoader.searchAnchor
            // Keep a non-zero width while a newly activated TabExtensionSlot
            // pane waits for its first polish, so Column.forceLayout() positions
            // every card synchronously before a cross-tab reveal scrolls.
            width: parent && parent.width > 0 ? parent.width : Math.max(1, col._scroller ? col._scroller.centeredContentWidth : 1)
            height: cardLoader.active && cardLoader.implicitHeight > 0 ? cardLoader.implicitHeight : col.placeholderHeight
            active: _everInView
            asynchronous: true

            function _checkInView(): void {
                if (!cardLoader || cardLoader._everInView || !col || !col.tabActive || !col.visible || !col._layoutReady)
                    return;
                const scroller = col._scroller;
                if (!scroller || !scroller.contentItem || scroller.searchAnchorsClosed === true)
                    return;
                const top = cardLoader.mapToItem(scroller.contentItem, 0, 0).y;
                if ((top + col.placeholderHeight) >= (scroller.contentY - col.buildBuffer) && top <= (scroller.contentY + scroller.height + col.buildBuffer))
                    cardLoader._everInView = true;
            }

            onYChanged: cardLoader._checkInView()

            Component.onCompleted: {
                Qt.callLater(function () {
                    if (cardLoader)
                        cardLoader._checkInView();
                });
                Qt.callLater(function () {
                    if (!cardLoader || !cardLoader.searchable)
                        return;
                    if (cardLoader.status === Loader.Ready && cardLoader._registeredAnchorItem !== null)
                        return;

                    const pg = col._scroller || SearchAnchors.pageFor(cardLoader);
                    if (pg && pg.searchAnchorsClosed !== true) {
                        cardLoader._anchorHost = pg;
                        const built = cardLoader.status === Loader.Ready ? (cardLoader.item as AnimationEventCard) : null;
                        const target = (built && built.settingsCard) ? built.settingsCard : cardLoader;
                        cardLoader._registeredAnchorItem = target;
                        pg.registerSearchAnchor(cardLoader.searchAnchor, target);
                    }
                });
                Qt.callLater(function () {
                    if (!cardLoader || cardLoader.extraAnchors.length === 0)
                        return;
                    if (cardLoader.status === Loader.Ready)
                        return;

                    const pg = col._scroller || SearchAnchors.pageFor(cardLoader);
                    if (!pg || pg.searchAnchorsClosed === true)
                        return;

                    cardLoader._anchorHost = pg;
                    for (let i = 0; i < cardLoader.extraAnchors.length; ++i)
                        pg.registerSearchAnchor(cardLoader.extraAnchors[i], cardLoader);
                });
            }

            Component.onDestruction: {
                if (!cardLoader.searchable && cardLoader.extraAnchors.length === 0)
                    return;

                const pg = cardLoader._anchorHost || SearchAnchors.pageFor(cardLoader);
                cardLoader._anchorHost = null;
                if (!pg)
                    return;

                if (cardLoader.searchable)
                    SearchAnchors.unregisterAnchor(pg, cardLoader.searchAnchor, cardLoader._registeredAnchorItem);
                for (let i = 0; i < cardLoader.extraAnchors.length; ++i)
                    SearchAnchors.unregisterAnchor(pg, cardLoader.extraAnchors[i], cardLoader);
            }

            onLoaded: {
                if (!cardLoader.searchable)
                    return;

                const pg = cardLoader._anchorHost || col._scroller || SearchAnchors.pageFor(cardLoader);
                const built = cardLoader.item as AnimationEventCard;
                if (pg && pg.searchAnchorsClosed !== true && built && built.settingsCard) {
                    cardLoader._anchorHost = pg;
                    cardLoader._registeredAnchorItem = built.settingsCard;
                    pg.registerSearchAnchor(cardLoader.searchAnchor, built.settingsCard);
                }
            }

            Connections {
                target: col._scroller

                function onContentYChanged() {
                    cardLoader._checkInView();
                }
                function onHeightChanged() {
                    cardLoader._checkInView();
                }
            }

            Connections {
                target: col

                function onTabActiveChanged() {
                    cardLoader._checkInView();
                }
                function onVisibleChanged() {
                    cardLoader._checkInView();
                }
                function on_ScrollerChanged() {
                    cardLoader._checkInView();
                }
            }

            sourceComponent: AnimationEventCard {
                width: cardLoader.width
                eventPath: cardLoader.modelData.eventPath
                eventLabel: cardLoader.modelData.eventLabel
                shaders: col.controller.parts.shaders
                presets: col.controller.parts.presets
                isParentNode: cardLoader.modelData.isParentNode === true
                collapsible: true
                simpleTiming: col.simpleTiming
                previewAllowed: col.tabActive
                mirrorPaths: cardLoader.modelData.mirrorPaths || []
                pageEventLabels: col._eventLabels
                extraComponent: cardLoader.modelData.extraComponent || null
            }
        }
    }
}
