// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import "../../js/SearchAnchorHelpers.js" as SearchAnchors
import org.phosphor.placementsettings

/**
 * A SettingsFlickable that renders a list of AnimationEventCards with
 * viewport-gated lazy construction: only cards whose slot intersects the
 * visible viewport (plus a build-ahead buffer) are instantiated. Each
 * AnimationEventCard embeds a heavy AnimationProfileEditor (curve Canvas,
 * shader picker, sliders, dialogs), so building a whole page of them
 * eagerly was the dominant first-visit cost on the animation-event pages.
 *
 * The root stays a SettingsFlickable so the Kirigami.WheelHandler (Plasma
 * wheel-scroll speed, bug 385836) is preserved untouched. There is no ListView
 * and no re-derived wheel math. Cards are recycle-safe: AnimationEventCard
 * holds no persistent state of its own (its Component.onCompleted re-reads
 * from the animations controller), so a freshly-built card always
 * shows the committed tree state. Each Loader LATCHES active once it
 * enters the viewport and never unloads, so no transient UI (open dialogs,
 * focus, master-toggle collapse state) is lost on scroll.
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
    required property ApplicationController settingsApp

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
    readonly property real buildBuffer: Kirigami.Units.gridUnit * 20
    // Placeholder height a not-yet-built card reserves in the layout so
    // contentHeight (and scroll position) stays stable until the real card
    // materializes. Sized to a collapsed card (header + inheritance banner
    // + "Current:" line).
    readonly property real placeholderHeight: Kirigami.Units.gridUnit * 7

    contentHeight: col.implicitHeight
    clip: true

    ColumnLayout {
        id: col

        width: page.width
        spacing: Kirigami.Units.smallSpacing

        // Optional page-level orientation banner, mirroring the decoration
        // surface pages. Pages with an "All" cascade parent set `headerText`
        // to a short inheritance explainer; pages without one leave it empty
        // and rely on the per-card banners alone.
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            Layout.bottomMargin: Kirigami.Units.smallSpacing
            type: Kirigami.MessageType.Information
            visible: page.headerText.length > 0
            text: page.headerText
        }

        Loader {
            Layout.fillWidth: true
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
                // lazily as it enters view (card arg is null → scroll+pulse
                // only, no expand). Registration is purely additive: it never
                // touches the viewport/latching logic above.
                readonly property string searchAnchor: cardLoader.modelData.eventPath || ""
                // Only leaf events are addressable. Parent rows ("All X
                // Events") carry isParentNode: true and are page-level group
                // headers, not a single animation event.
                readonly property bool searchable: cardLoader.modelData.isParentNode !== true && cardLoader.searchAnchor.length > 0
                // The anchors of the rows in the card's extraComponent.
                readonly property var extraAnchors: cardLoader.modelData.extraAnchors || []

                Layout.fillWidth: true
                // Reserve the real card height once built (a Loader's
                // implicitHeight reflects its loaded item's implicitHeight),
                // placeholder otherwise. Reading `cardLoader.implicitHeight`
                // rather than `item.implicitHeight` keeps the access typed,
                // because `Loader.item` is an untyped QtObject. `> 0` covers the
                // async window where active is true but item not yet built.
                Layout.preferredHeight: cardLoader.active && cardLoader.implicitHeight > 0 ? cardLoader.implicitHeight : page.placeholderHeight
                active: _everInView
                asynchronous: true
                // Deliberately NOT `visible: active`. QtQuick.Layouts
                // excludes invisible items from layout entirely, so an
                // inactive (not-yet-built) Loader marked invisible would
                // reserve ZERO height instead of `placeholderHeight`. Every
                // card's `y` would then collapse toward 0, the viewport test
                // below would see them all on-screen, and the whole page
                // would build at once, which defeats the virtualization. An
                // inactive Loader has no `item`, so it paints nothing while
                // visible; leaving it visible keeps it a layout participant
                // that carries the placeholder height.

                // Imperative one-shot latch. A declarative `Binding { when:
                // <reads y> }` loops: building the card changes
                // Layout.preferredHeight, which makes the ColumnLayout
                // re-assign every child's `y` in the same pass, re-firing
                // the `when` that reads `y`. Qt flags that as a binding
                // loop. Checking imperatively on the relevant change signals
                // and returning once latched breaks the cycle. `y` is read
                // live but never bound; placeholderHeight (constant)
                // estimates the slot's bottom so the build height never
                // feeds back in. A ColumnLayout derives a child's `y` from
                // the items ABOVE it, never from this Loader's own
                // height/active, so reading `y` here is safe.
                function _checkInView() {
                    if (cardLoader._everInView)
                        return;
                    // Fast page-switching can destroy this delegate while a
                    // queued Qt.callLater / onYChanged is still pending; the
                    // dying context resolves `page` to undefined. Bail instead
                    // of throwing a TypeError reading page.placeholderHeight.
                    if (!page)
                        return;
                    const top = cardLoader.y;
                    if ((top + page.placeholderHeight) >= (page.contentY - page.buildBuffer) && top <= (page.contentY + page.height + page.buildBuffer))
                        cardLoader._everInView = true;
                }
                onYChanged: cardLoader._checkInView()
                // Deferred one tick: a ColumnLayout assigns child `y` on a
                // polish pass AFTER Component.onCompleted runs, so a check
                // here would read the pre-layout `y` (0 for every card) and
                // latch the whole page in-view. Qt.callLater runs the first
                // check once layout has positioned this Loader, so the
                // viewport test sees the real slot position. Later re-checks
                // come from onYChanged / the page Connections below.

                /// Exactly what was handed to registerSearchAnchor, so
                /// Component.onDestruction unregisters the SAME object rather
                /// than recomputing an identity that can diverge. A mismatch
                /// fails the registry's identity check silently, leaking the
                /// entry and blocking re-registration for the page's lifetime.
                property Item _registeredAnchorItem: null

                Component.onCompleted: {
                    Qt.callLater(cardLoader._checkInView);
                    // Defer registration like SettingsRow does: the parent
                    // chain up to the page only settles after construction.
                    // Register the Loader itself so a reveal can scroll + pulse
                    // before the card exists; onLoaded re-registers the card.
                    Qt.callLater(function () {
                        // The delegate can be destroyed before this coalesced
                        // call runs (fast page switching, eventModel
                        // reassignment), leaving cardLoader null. This is the same
                        // guard _checkInView carries for the same reason.
                        if (!cardLoader || !cardLoader.searchable)
                            return;

                        var pg = SearchAnchors.pageFor(cardLoader);
                        if (pg) {
                            cardLoader._registeredAnchorItem = cardLoader;
                            pg.registerSearchAnchor(cardLoader.searchAnchor, cardLoader);
                        }
                    });
                    // The rows of the card's extraComponent register their
                    // own anchors when the card is built. Until then the
                    // Loader stands in for them, as it does for the event
                    // anchor above. A row registers through its own
                    // Qt.callLater once it is built, which replaces the
                    // Loader. If the card is already built when this call
                    // runs, the rows have their own anchors, so the Loader
                    // does not register over them.
                    Qt.callLater(function () {
                        if (!cardLoader || cardLoader.extraAnchors.length === 0)
                            return;
                        if (cardLoader.status === Loader.Ready)
                            return;

                        var pg = SearchAnchors.pageFor(cardLoader);
                        if (!pg)
                            return;

                        for (var i = 0; i < cardLoader.extraAnchors.length; ++i)
                            pg.registerSearchAnchor(cardLoader.extraAnchors[i], cardLoader);
                    });
                }
                Component.onDestruction: {
                    if (!cardLoader.searchable && cardLoader.extraAnchors.length === 0)
                        return;

                    var pg = SearchAnchors.pageFor(cardLoader);
                    if (!pg)
                        return;

                    if (cardLoader.searchable)
                        pg.unregisterSearchAnchor(cardLoader.searchAnchor, cardLoader._registeredAnchorItem);
                    // Removes only an entry that is still this Loader's: a
                    // row that registered over it unregisters itself.
                    for (var i = 0; i < cardLoader.extraAnchors.length; ++i)
                        pg.unregisterSearchAnchor(cardLoader.extraAnchors[i], cardLoader);
                }
                // Once the card is built, re-register the anchor against the
                // card ITSELF rather than this Loader. revealAnchor expands a
                // collapsed card by walking UP from the registered item
                // (SearchAnchorHelpers.cardChainFor), and the SettingsCard is a
                // DESCENDANT of the Loader, so a Loader-registered anchor has
                // no card anywhere on its chain: a deep link scrolled to and
                // pulsed a card that stayed collapsed. Registering the card
                // makes it the head of its own chain, which the reveal seeds
                // explicitly for card-level anchors.
                //
                // The pre-build registration below still uses the Loader,
                // because until the card exists the Loader is the only thing
                // with a position to scroll to.
                onLoaded: {
                    if (!cardLoader.searchable)
                        return;

                    var pg = SearchAnchors.pageFor(cardLoader);
                    var built = cardLoader.item as AnimationEventCard;
                    if (pg && built && built.settingsCard) {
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
                    // Width is driven by the Loader (Layout.fillWidth →
                    // Loader.width → item.width); the card's implicitHeight
                    // drives Layout.preferredHeight above.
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
