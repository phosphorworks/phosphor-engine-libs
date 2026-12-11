// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import "../../js/AlgorithmCapabilities.js" as AlgoCaps
import org.phosphor.placementsettings

/**
 * @brief The simple-mode tiling surface (SimpleOnly counterpart of the
 * Algorithm page).
 *
 * Leads with the everyday tiling decisions in one card: WHICH algorithm
 * tiles your windows (picker + live preview + description), how wide the
 * master area is, and how many windows tile. The shared
 * TilingWindowHandlingCard and TilingFocusCard follow, so placement,
 * drag/overflow behavior, smart gaps and focus policy are all here too.
 * They are the same components the advanced Window page hosts. Left to advanced
 * mode: ratio step size, master count, custom script parameters and the
 * per-monitor overrides.
 *
 * Global scope only: unlike TilingAlgorithmPage there is no per-monitor
 * scope chip here, so every write goes to the global setting (or the
 * selected algorithm's global per-algorithm slot, matching the advanced
 * page's global path, never the flat global SplitRatio, which would
 * clobber sibling algorithms' slots).
 *
 * A per-monitor override authored in advanced mode WINS over anything edited
 * here, by design: an override is meant to take precedence over the global
 * slot this page writes. Simple mode is deliberately global-scope only (no
 * scope chip), so per-control feedback is not expressible; instead the card
 * leads with an inline message whenever any monitor carries an
 * Algorithm-subdomain override, pointing the user at advanced mode to inspect
 * or drop it. That card-level notice is the right granularity for a page that
 * has no per-monitor concept to annotate.
 */
SettingsFlickable {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context (PageRegistry::Entry::passesContext).
    // `controller` is this page's ConfigPage, with the data
    // tilingSimplePageEntries() in pagedata.cpp: the rows of the algorithm,
    // with the anchors of Tiling > Algorithm, and the two shared cards. Its
    // parts `scope` and `overrides` (the autotile overrides) give the
    // override notice, and `tuning` gives the algorithm catalog and the
    // per-algorithm tuning, which the sliders write. settingsApp is declared
    // even though this page does not read it: PageHost passes it to every
    // such page, and assigning it to a page that lacks the property logs an
    // error.
    required property QtObject controller
    required property ApplicationController settingsApp

    readonly property QtObject tuning: root.controller.parts.tuning
    readonly property int algorithmPreviewWidth: Kirigami.Units.gridUnit * 18
    readonly property int algorithmPreviewHeight: Kirigami.Units.gridUnit * 10
    // The algorithm catalog. Its NOTIFY-backed binding self-refreshes when
    // the list changes, so no imperative refresh is needed.
    property var _cachedAlgos: root.tuning.algorithms || []
    // The persisted default algorithm.
    readonly property string savedAlgorithm: root.controller.values.defaultAlgorithm
    // Working algorithm for preview/capability lookups. Imperative for the
    // same reason as on TilingAlgorithmPage: the combo's currentValue
    // transiently resets while its model rebuilds after a Save.
    property string selectedAlgorithm: root.savedAlgorithm
    // The reserved "explicitly no algorithm" word
    // (PhosphorZones::NoTilingAlgorithm). See the twin on TilingAlgorithmPage.
    readonly property string _noAlgorithmToken: "none"

    readonly property var algoCapabilities: AlgoCaps.capabilitiesFor(root._cachedAlgos, root.selectedAlgorithm)
    readonly property bool algoSupportsSplitRatio: AlgoCaps.supportsSplitRatio(algoCapabilities)
    readonly property bool algoCenterLayout: AlgoCaps.centerLayout(algoCapabilities)
    // Saved per-algorithm tuning (split ratio, master count, max windows) for
    // the selected algorithm. It feeds the preview and re-seeds the ratio
    // slider on algorithm change. Custom params are read once per algorithm
    // for the preview; the simple page never edits them.
    property var algoSettings: ({})
    property var previewCustomParams: ({})
    // Bumped whenever the per-screen store changes, so the override probe
    // below re-runs. hasOverrides() is a Q_INVOKABLE with no NOTIFY of its
    // own, and the screen list alone does not change when an override is
    // added or cleared.
    property int _perScreenRevision: 0
    // True when ANY connected monitor carries an Algorithm-subdomain override.
    // Those shadow every write this page makes, and simple mode shows no scope
    // chip, so the card says so instead of moving a slider that changes
    // nothing for that monitor.
    readonly property bool hasPerMonitorAlgorithmOverride: {
        // Named so the binding registers a dependency on it.
        const revision = root._perScreenRevision;
        const list = revision >= 0 ? (root.controller.parts.scope.screens || []) : [];
        for (let i = 0; i < list.length; ++i) {
            if (root.controller.parts.overrides.hasOverrides(list[i].name, "algorithm") === true)
                return true;
        }
        return false;
    }

    Connections {
        function onChanged() {
            root._perScreenRevision++;
        }

        target: root.controller.parts.overrides
    }

    function _seedFromAlgorithm() {
        root.algoSettings = root.tuning.algorithmSettingsFor(root.selectedAlgorithm);
        const defs = root.tuning.customParamsForAlgorithm(root.selectedAlgorithm) || [];
        let m = {};
        for (let i = 0; i < defs.length; ++i) {
            const d = defs[i];
            m[d.name] = (d.value !== undefined ? d.value : d.defaultValue);
        }
        root.previewCustomParams = m;
    }

    // Set while this page's own sliders write a per-algorithm slot, so the
    // resulting store NOTIFY does not re-seed mid-drag and fight the live
    // handle (same pattern as the animation defaults editor's committing
    // guard).
    //
    // Raised and lowered around the setter call in ONE statement block, which
    // is only correct because the signal it guards against,
    // autotilePerAlgorithmSettingsChanged (which the tuning part forwards
    // directly as perAlgorithmSettingsChanged), is emitted SYNCHRONOUSLY by
    // Settings::setAutotilePerAlgorithmSettings (the Q_EMIT sits
    // directly after the store write, same thread, direct connection). If that
    // setter ever grows a save timer or a queued emit, the flag would already
    // be down when the signal lands and _seedFromAlgorithm would fight the
    // drag. Lower it from Qt.callLater at that point, not before.
    property bool _committingSlot: false

    onSelectedAlgorithmChanged: _seedFromAlgorithm()
    // A Luau hot-reload re-reads the catalog, and can change the script's
    // parameter declarations and its own defaults, both of which the seed
    // reads. Nothing else re-runs it for the algorithm already selected.
    on_CachedAlgosChanged: _seedFromAlgorithm()
    Component.onCompleted: _seedFromAlgorithm()

    // External per-algorithm slot changes (a Discard, a profile switch, an
    // edit on the advanced Algorithm page in the same session) move the
    // saved tuning under us. Follow them.
    Connections {
        function onPerAlgorithmSettingsChanged() {
            if (!root._committingSlot)
                root._seedFromAlgorithm();
        }

        target: root.tuning
    }

    // External edits (a Discard, a profile switch, a rule apply) move the
    // persisted default under us. Follow it.
    onSavedAlgorithmChanged: root.selectedAlgorithm = root.savedAlgorithm

    contentHeight: content.implicitHeight
    clip: true

    ColumnLayout {
        id: content

        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        SettingsCard {
            Layout.fillWidth: true
            headerText: PlacementI18n.i18n("Tiling")
            searchAnchor: "tilingSimple"
            // Matches every shared card below it, and the advanced
            // counterpart's lead card. A non-collapsible card at the top of a
            // page of collapsible ones reads as a broken affordance.
            collapsible: true

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                Kirigami.InlineMessage {
                    Layout.fillWidth: true
                    Layout.leftMargin: Kirigami.Units.largeSpacing
                    Layout.rightMargin: Kirigami.Units.largeSpacing
                    type: Kirigami.MessageType.Information
                    visible: root.hasPerMonitorAlgorithmOverride
                    text: PlacementI18n.i18n("At least one monitor has its own tiling settings, which take priority over the values below. Switch to advanced mode to see or remove them.")
                }

                // Preview, description and picker: the shared block, also
                // hosted by TilingAlgorithmPage. Fed from the saved tuning
                // instead of live slider handles, and with no window-count
                // caption, since this page leads with the picker itself.
                //
                AlgorithmPreviewCard {
                    Layout.fillWidth: true
                    algorithms: root.controller.parts.algorithms
                    catalog: root.controller.parts.catalog
                    previewWidth: root.algorithmPreviewWidth
                    previewHeight: root.algorithmPreviewHeight
                    searchAnchor: "simpleAlgorithm"
                    algorithmId: root.selectedAlgorithm
                    description: AlgoCaps.description(root.algoCapabilities)
                    currentAlgorithmId: root.savedAlgorithm
                    windowCount: maxWindowsSlider.slider.value
                    // An algorithm with no ratio control of its own draws at the
                    // ratio the catalog declares for it. An algorithm the
                    // catalog does not describe at all yields undefined there,
                    // which must not reach this `real` property, so fall back to
                    // the user's configured global ratio rather than a literal.
                    splitRatio: {
                        // The slider works in percent; the preview takes the
                        // fraction.
                        if (root.algoSupportsSplitRatio)
                            return masterRatioSlider.slider.value / 100;

                        const catalogRatio = AlgoCaps.defaultSplitRatio(root.algoCapabilities);
                        return catalogRatio !== undefined ? catalogRatio : root.controller.values.masterRatio;
                    }
                    supportsMasterCount: AlgoCaps.supportsMasterCount(root.algoCapabilities)
                    masterCount: root.algoSettings.masterCount !== undefined ? root.algoSettings.masterCount : root.controller.values.masterCount
                    customParams: root.previewCustomParams
                    zoneNumberDisplay: AlgoCaps.zoneNumberDisplay(root.algoCapabilities)
                    onAlgorithmActivated: selectedId => {
                        // An empty id means the combo's model rebuilt under the
                        // selection. Fall back to the persisted default.
                        const algoId = selectedId === "" ? root.savedAlgorithm : selectedId;
                        // The persisted default can be the reserved opt-out
                        // word (the library card's Clear Default), which is
                        // not a pickable algorithm on this page. A rebuild
                        // under a cleared default just keeps state.
                        if (algoId === root._noAlgorithmToken)
                            return;
                        root.selectedAlgorithm = algoId;
                        root.controller.values.defaultAlgorithm = algoId;
                    }
                }

                SettingsSeparator {
                    enabled: root.algoSupportsSplitRatio
                }

                SettingsRow {
                    enabled: root.algoSupportsSplitRatio
                    title: root.algoCenterLayout ? PlacementI18n.i18n("Center ratio") : PlacementI18n.i18n("Master ratio")
                    searchAnchor: "simpleMasterRatio"
                    description: root.algoCenterLayout ? PlacementI18n.i18n("Width proportion allocated to the center column") : PlacementI18n.i18n("Width proportion allocated to the master area")

                    SettingsSlider {
                        id: masterRatioSlider

                        accessibleName: root.algoCenterLayout ? PlacementI18n.i18n("Center ratio") : PlacementI18n.i18n("Master ratio")
                        // Percent units, as on TilingAlgorithmPage: a step of
                        // 0.05 lands on values like 0.30000000000000004, which
                        // were written as-is and never compare equal to a
                        // saved 0.3. Whole percent steps, divided on write.
                        from: Math.round(root.controller.meta("masterRatio").minimum * 100)
                        to: Math.round(root.controller.meta("masterRatio").maximum * 100)
                        stepSize: 5
                        value: Math.round((root.algoSettings.splitRatio !== undefined ? root.algoSettings.splitRatio : root.controller.values.masterRatio) * 100)
                        formatValue: function (v) {
                            return PlacementI18n.i18nc("a whole-number percentage", "%1%", Math.round(v));
                        }
                        onMoved: value => {
                            const ratio = Math.round(value) / 100;
                            // Per-algorithm slot for the selected algorithm.
                            // It is the same global path the Algorithm page uses.
                            let m = Object.assign({}, root.algoSettings);
                            m.splitRatio = ratio;
                            root.algoSettings = m;
                            // try/finally: QML has no RAII, and a throw here
                            // would latch the flag permanently, after which
                            // this page silently stops following a Discard,
                            // a profile switch or an advanced-page edit.
                            root._committingSlot = true;
                            try {
                                root.tuning.setAlgorithmSplitRatio(root.selectedAlgorithm, ratio);
                            } finally {
                                root._committingSlot = false;
                            }
                        }
                    }
                }

                // Gated with the row it adjoins, so the pair collapses
                // together and leaves no dangling rule line.
                SettingsSeparator {
                    enabled: root.selectedAlgorithm !== root._noAlgorithmToken
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Max windows")
                    searchAnchor: "simpleMaxWindows"
                    description: PlacementI18n.i18n("Maximum number of windows to tile")
                    // See the twin on TilingAlgorithmPage: with the default
                    // cleared there is no algorithm to tune, the controller
                    // refuses the write, and a live slider would silently
                    // discard the drag on reload. SettingsRow is
                    // `visible: enabled && …`, so this collapses the row.
                    enabled: root.selectedAlgorithm !== root._noAlgorithmToken

                    SettingsSlider {
                        id: maxWindowsSlider

                        accessibleName: PlacementI18n.i18n("Maximum windows")
                        from: root.controller.meta("maxWindows").minimum
                        to: root.controller.meta("maxWindows").maximum
                        stepSize: 1
                        value: root.algoSettings.maxWindows !== undefined ? root.algoSettings.maxWindows : root.controller.values.maxWindows
                        formatValue: function (v) {
                            return Math.round(v).toString();
                        }
                        onMoved: value => {
                            let m = Object.assign({}, root.algoSettings);
                            m.maxWindows = Math.round(value);
                            root.algoSettings = m;
                            // try/finally: QML has no RAII, and a throw here
                            // would latch the flag permanently, after which
                            // this page silently stops following a Discard,
                            // a profile switch or an advanced-page edit.
                            root._committingSlot = true;
                            try {
                                root.tuning.setAlgorithmMaxWindows(root.selectedAlgorithm, Math.round(value));
                            } finally {
                                root._committingSlot = false;
                            }
                        }
                    }
                }
            }
        }

        // The shared cards below are the same components the advanced
        // Tiling → Window page hosts, with full parity (Smart gaps included),
        // no forked rows.
        TilingWindowHandlingCard {
            Layout.fillWidth: true
            controller: root.controller
        }

        TilingFocusCard {
            Layout.fillWidth: true
            controller: root.controller
        }
    }
}
