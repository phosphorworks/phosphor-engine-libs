// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import "../../js/SearchAnchorHelpers.js" as SearchAnchors
import QtQuick
import Phosphor.Design
import Phosphor.Settings
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings

/**
 * A SettingsFlickable that renders a list of AnimationEventCards with
 * viewport-gated lazy construction: only cards whose slot intersects the
 * visible viewport (plus a build-ahead buffer) are instantiated. Each
 * AnimationEventCard embeds a heavy AnimationProfileEditor (curve Canvas,
 * shader picker, sliders, dialogs), so building a whole page of them
 * eagerly was the dominant first-visit cost on the animation-event pages.
 *
 * Cards are recycle-safe: AnimationEventCard holds no persistent state of its
 * own (its Component.onCompleted re-reads from the animations controller), so
 * a freshly-built card always shows the committed tree state. Each Loader
 * LATCHES active once it enters the viewport and never unloads, so no
 * transient UI (open dialogs, focus, collapse state) is lost on scroll.
 *
 * Consumers provide `eventModel` (and an Accessible.name):
 *
 *   AnimationEventCardList {
 *       Accessible.name: PlacementI18n.i18n("Window animation events")
 *       headerText: PlacementI18n.i18n("…optional orientation banner…")
 *       eventModel: [ { eventPath, eventLabel, isParentNode }, ... ]
 *       // an entry can add extraComponent and extraAnchors, see below
 *       simpleTiming: true                       // optional, see below
 *       headerComponent: Component { ... }       // optional, rendered BELOW headerText
 *   }
 */
SettingsFlickable {
    id: page

    // PageHost sets both before the page's bindings run, because the registry
    // entry of every page rooted here passes context. `controller` is the
    // page's ConfigPage, with the animations controller as its `shaders`
    // part and the animation presets as its `presets` part. settingsApp is
    // declared even though the list does not read it: PageHost passes it to
    // every such page.
    required property QtObject controller
    required property PhosphorControl.ApplicationController settingsApp

    /// Ordered list of `{ eventPath: string, eventLabel: string,
    /// isParentNode: bool, mirrorPaths?: [string],
    /// extraComponent?: Component, extraAnchors?: [string] }`, with one
    /// AnimationEventCard per entry, in order. `mirrorPaths` is optional
    /// and makes the card write its edits to those extra paths as well
    /// (see AnimationEventCard.mirrorPaths). `extraComponent` is optional:
    /// rows of the page that belong to this one event, shown in its card
    /// (see AnimationEventCard.extraComponent). `extraAnchors` names the
    /// search anchors of those rows. The rows register them when the card is
    /// built, and until then this list registers them on the card's
    /// placeholder, so a search reaches a row whose card is not built yet.
    property var eventModel: []
    /// `eventLabel` by `eventPath`, so a card can name an ancestor card of this page.
    readonly property var _eventLabels: {
        const labels = {};
        for (const entry of page.eventModel)
            labels[entry.eventPath] = entry.eventLabel;
        return labels;
    }
    /// Optional orientation banner rendered above the cards. Empty = none.
    /// Pages with an "All" cascade parent use it for a short inheritance
    /// explainer, mirroring the decoration surface pages.
    property string headerText: ""
    /// Optional Component instantiated above the event cards (below the
    /// banner). It lets a consumer lead with page-level controls (e.g. the
    /// simple-mode enable + speed card) while the event cards themselves
    /// stay the shared per-event surface.
    property Component headerComponent: null
    /// Forwarded to every card: hide the timing-mode machinery, keeping
    /// duration + shader + parameters (the simple-mode card shape).
    property bool simpleTiming: false

    // Build-ahead margin above/below the visible viewport so a card is
    // built slightly before it scrolls into view. This keeps a fast flick from
    // landing on an un-built placeholder.
    readonly property real buildBuffer: Metrics.lineBody * 20
    // Placeholder height a not-yet-built card reserves in the layout so
    // contentHeight (and scroll position) stays stable until the real card
    // materializes. Sized to a collapsed card (header + inheritance banner
    // + "Current:" line).
    readonly property real placeholderHeight: Metrics.lineBody * 7

    contentWidth: width
    naturalContentHeight: col.implicitHeight + 2 * Metrics.pageMargin

    Column {
        id: col

        x: page.centeredContentX
        y: Metrics.space8
        width: page.centeredContentWidth
        spacing: Metrics.gapSection

        // Optional page-level orientation banner, mirroring the decoration
        // surface pages. Pages with an "All" cascade parent set `headerText`
        // to a short inheritance explainer; pages without one leave it empty
        // and rely on the per-card banners alone.
        InlineMessage {
            objectName: "pageHeaderBanner"
            width: parent.width
            kind: "info"
            visible: page.headerText.length > 0
            text: page.headerText
        }

        Loader {
            id: headerLoader

            objectName: "pageHeaderLoader"
            width: parent.width
            active: page.headerComponent !== null
            visible: active
            sourceComponent: page.headerComponent
        }

        Repeater {
            model: page.eventModel

            // One latching, viewport-gated Loader per event. The Loader is
            // the layout participant. It carries the placeholder height
            // until built, then tracks the card's real height.
            Loader {
                id: cardLoader

                required property var modelData

                // Latch: once the card has entered the viewport it stays
                // built. `_everInView` flips true and never back. A card with
                // extra rows builds at once: the rows of another module
                // (an ExtensionSlot) register their search anchors only once
                // they exist, so a search could not reach them otherwise.
                property bool _everInView: !!cardLoader.modelData.extraComponent

                // Deep-link reveal: register this delegate under its event's
                // path so global search can scroll the page to it. The OUTER
                // Loader always exists (with reserved placeholder height) even
                // before its card builds, so it is the stable reveal target.
                // revealAnchor scrolls to + pulses it, and the card builds
                // lazily as it enters view. Registration is purely additive: it
                // never touches the viewport/latching logic above.
                readonly property string searchAnchor: cardLoader.modelData.eventPath || ""
                // Only leaf events are addressable. Parent rows ("All X
                // Events") carry isParentNode: true and are page-level group
                // headers, not a single animation event.
                readonly property bool searchable: cardLoader.modelData.isParentNode !== true && cardLoader.searchAnchor.length > 0
                // The anchors of the rows in the card's extraComponent.
                readonly property var extraAnchors: cardLoader.modelData.extraAnchors || []

                /// Exactly what was handed to registerSearchAnchor, so
                /// Component.onDestruction unregisters the SAME object rather
                /// than recomputing an identity that can diverge.
                property Item _registeredAnchorItem: null
                property QtObject _anchorHost: null

                objectName: "eventCardLoader_" + cardLoader.searchAnchor
                width: parent ? parent.width : 0
                // Reserve the real card height once built (a Loader's
                // implicitHeight reflects its loaded item's implicitHeight),
                // placeholder otherwise. `> 0` covers the async window where
                // active is true but item not yet built.
                height: cardLoader.active && cardLoader.implicitHeight > 0 ? cardLoader.implicitHeight : page.placeholderHeight
                active: _everInView
                asynchronous: true
                // Deliberately NOT `visible: active`. Column skips invisible
                // children, so an inactive Loader marked invisible would
                // reserve ZERO height instead of `placeholderHeight`. Every
                // card's `y` would then collapse toward 0, the viewport test
                // below would see them all on-screen, and the whole page
                // would build at once, which defeats the virtualization.

                // Imperative one-shot latch. Checking imperatively on the
                // relevant change signals and returning once latched breaks
                // any `y` <-> `height` binding cycle.
                function _checkInView(): void {
                    // Fast page-switching can destroy this delegate while a
                    // queued Qt.callLater / onYChanged is still pending; the
                    // dying context resolves `cardLoader` or `page` to null/undefined.
                    if (!cardLoader || cardLoader._everInView || !page)
                        return;
                    const top = col.y + cardLoader.y;
                    if ((top + page.placeholderHeight) >= (page.contentY - page.buildBuffer) && top <= (page.contentY + page.height + page.buildBuffer))
                        cardLoader._everInView = true;
                }

                onYChanged: cardLoader._checkInView()

                Component.onCompleted: {
                    Qt.callLater(function () {
                        if (cardLoader)
                            cardLoader._checkInView();
                    });
                    // Defer registration so the parent chain settles after
                    // construction. Register the Loader itself so a reveal can
                    // scroll + pulse before the card exists; onLoaded
                    // re-registers the card's SettingSection.
                    Qt.callLater(function () {
                        if (!cardLoader || !cardLoader.searchable)
                            return;
                        if (cardLoader.status === Loader.Ready && cardLoader._registeredAnchorItem !== null)
                            return;

                        const pg = SearchAnchors.pageFor(cardLoader);
                        if (pg) {
                            cardLoader._anchorHost = pg;
                            const built = cardLoader.status === Loader.Ready ? (cardLoader.item as AnimationEventCard) : null;
                            const target = (built && built.settingsCard) ? built.settingsCard : cardLoader;
                            cardLoader._registeredAnchorItem = target;
                            pg.registerSearchAnchor(cardLoader.searchAnchor, target);
                        }
                    });
                    // The rows of the card's extraComponent register their
                    // own anchors when the card is built. Until then the
                    // Loader stands in for them, as it does for the event
                    // anchor above.
                    Qt.callLater(function () {
                        if (!cardLoader || cardLoader.extraAnchors.length === 0)
                            return;
                        if (cardLoader.status === Loader.Ready)
                            return;

                        const pg = SearchAnchors.pageFor(cardLoader);
                        if (!pg)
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
                        pg.unregisterSearchAnchor(cardLoader.searchAnchor, cardLoader._registeredAnchorItem);
                    for (let i = 0; i < cardLoader.extraAnchors.length; ++i)
                        pg.unregisterSearchAnchor(cardLoader.extraAnchors[i], cardLoader);
                }

                // Once the card is built, re-register the anchor against the
                // card's SettingSection rather than this Loader so revealAnchor
                // expands a collapsed card cleanly.
                onLoaded: {
                    if (!cardLoader.searchable)
                        return;

                    const pg = cardLoader._anchorHost || SearchAnchors.pageFor(cardLoader);
                    const built = cardLoader.item as AnimationEventCard;
                    if (pg && built && built.settingsCard) {
                        cardLoader._anchorHost = pg;
                        cardLoader._registeredAnchorItem = built.settingsCard;
                        pg.registerSearchAnchor(cardLoader.searchAnchor, built.settingsCard);
                    }
                }

                Connections {
                    target: page

                    function onContentYChanged() {
                        cardLoader._checkInView();
                    }
                    function onHeightChanged() {
                        cardLoader._checkInView();
                    }
                }

                sourceComponent: AnimationEventCard {
                    width: cardLoader.width
                    eventPath: cardLoader.modelData.eventPath
                    eventLabel: cardLoader.modelData.eventLabel
                    shaders: page.controller.parts.shaders
                    presets: page.controller.parts.presets
                    isParentNode: cardLoader.modelData.isParentNode === true
                    collapsible: true
                    simpleTiming: page.simpleTiming
                    // Optional per-entry write-mirrors, so one card can
                    // drive a group of analogous events.
                    mirrorPaths: cardLoader.modelData.mirrorPaths || []
                    pageEventLabels: page._eventLabels
                    extraComponent: cardLoader.modelData.extraComponent || null
                }
            }
        }
    }
}
