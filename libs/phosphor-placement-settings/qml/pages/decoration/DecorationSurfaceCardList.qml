// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import org.phosphor.placementsettings

/**
 * A SettingsFlickable that renders a list of DecorationSurfaceCards with
 * viewport-gated lazy construction. It is the decoration-side mirror of
 * AnimationEventCardList. Only cards whose slot intersects the visible
 * viewport (plus a build-ahead buffer) are instantiated; each
 * DecorationSurfaceCard embeds a ChainEditor (per-pack ShaderParamsEditor,
 * color dialogs), so building a whole page eagerly is the dominant
 * first-visit cost. See AnimationEventCardList for the full rationale of the
 * latching viewport gate; this is the same pattern with a surface model.
 *
 * Cards are recycle-safe: DecorationSurfaceCard holds one deliberately
 * non-persisted piece of session state (the _editorLatch that keeps the chain
 * editor open before a first edit) and derives everything else from the
 * controller in Component.onCompleted, so a freshly-built card always shows
 * the committed tree state with the editor closed. Each Loader LATCHES active
 * once it enters the viewport and never unloads, and PageHost caches a
 * visited page's Loader for the application session, so a built card's latch
 * survives until the settings window closes.
 *
 * Consumers provide `surfaceModel` (and an Accessible.name):
 *
 *   DecorationSurfaceCardList {
 *       Accessible.name: PlacementI18n.i18n("Window decoration surfaces")
 *       headerText: PlacementI18n.i18n("…optional orientation banner…")
 *       surfaceModel: [ { surfacePath, cardLabel, alwaysEnabled,
 *                         isParentNode }, … ]
 *   }
 */
SettingsFlickable {
    id: page

    // PageHost sets both before the page's bindings run, because the registry
    // entry of every page rooted here passes context. `controller` is the
    // page's ConfigPage, with the decoration controller as its `shaders`
    // part, the surface presets as its `presets` part and the pointer presets
    // as its `pointerPresets` part. settingsApp is declared even though the
    // list does not read it: PageHost passes it to every such page.
    required property QtObject controller
    required property ApplicationController settingsApp

    /// Ordered list of `{ surfacePath: string, cardLabel: string (i18n),
    /// alwaysEnabled: bool, isParentNode: bool }`,
    /// with one DecorationSurfaceCard per entry.
    property var surfaceModel: []
    /// Optional orientation banner rendered above the cards. Empty = none.
    property string headerText: ""

    // Build-ahead margin above/below the visible viewport so a card is built
    // slightly before it scrolls into view.
    readonly property real buildBuffer: Kirigami.Units.gridUnit * 20
    // Placeholder height a not-yet-built card reserves so contentHeight (and
    // scroll position) stays stable until the real card materializes. Sized to
    // a collapsed card (header + inheritance banner + "Current:" line).
    readonly property real placeholderHeight: Kirigami.Units.gridUnit * 7

    contentHeight: col.implicitHeight
    clip: true

    ColumnLayout {
        id: col

        width: page.width
        spacing: Kirigami.Units.smallSpacing

        // Optional page-level orientation banner (the decoration pages carry a
        // short inheritance-model explainer; the animation pages rely on the
        // per-card banners alone, so this is opt-in via `headerText`).
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            Layout.bottomMargin: Kirigami.Units.smallSpacing
            type: Kirigami.MessageType.Information
            visible: page.headerText.length > 0
            text: page.headerText
        }

        Repeater {
            model: page.surfaceModel

            // One latching, viewport-gated Loader per surface. The Loader is the
            // layout participant. It carries the placeholder height until built,
            // then tracks the card's real height. See AnimationEventCardList for
            // why this is imperative (not a declarative Binding) and why the
            // Loader stays `visible` while inactive.
            Loader {
                id: cardLoader

                required property var modelData

                property bool _everInView: false

                Layout.fillWidth: true
                Layout.preferredHeight: cardLoader.active && cardLoader.implicitHeight > 0 ? cardLoader.implicitHeight : page.placeholderHeight
                active: _everInView
                asynchronous: true

                function _checkInView() {
                    if (cardLoader._everInView)
                        return;
                    const top = cardLoader.y;
                    if ((top + page.placeholderHeight) >= (page.contentY - page.buildBuffer) && top <= (page.contentY + page.height + page.buildBuffer))
                        cardLoader._everInView = true;
                }
                onYChanged: cardLoader._checkInView()
                Component.onCompleted: Qt.callLater(cardLoader._checkInView)

                Connections {
                    target: page
                    function onContentYChanged() {
                        cardLoader._checkInView();
                    }
                    function onHeightChanged() {
                        cardLoader._checkInView();
                    }
                }

                sourceComponent: DecorationSurfaceCard {
                    surfacePath: cardLoader.modelData.surfacePath
                    cardLabel: cardLoader.modelData.cardLabel
                    alwaysEnabled: cardLoader.modelData.alwaysEnabled === true
                    isParentNode: cardLoader.modelData.isParentNode === true
                    bridge: page.controller.parts.shaders
                    presets: page.controller.parts.presets
                    pointerPresets: page.controller.parts.pointerPresets
                }
            }
        }
    }
}
