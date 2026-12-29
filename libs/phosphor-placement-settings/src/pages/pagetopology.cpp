// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The static topology of the settings pages:
//   * pageGroupChildren():    parent id → set of leaf child ids (dirtiness
//     propagation up collapsed categories).
//   * pageOwnedConfigKeys():  leaf id → (group, key) manifest (per-page
//     Reset / Discard).
//   * validPageNames():       the set of navigable leaf page ids.
//   * simplePageBackingPages(): condensed simple page id → the advanced leaf
//     ids whose settings it re-hosts (dirty/reset delegation).
//
// Virtual-parent → leaf resolution and the simple/advanced tiering both
// derive from the live page registry (PageRegistry::resolveToLeaf; per-page
// tiers declared in the metadata of the module,
// module/placement-module.json), so there is no static
// redirect table or simple-mode allowlist to keep in sync.

#include "pagetopology.h"
#include "placementsettingsnamespace.h"
#include "pages/pagekeys.h"
#include "pages/pagedata.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>

#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>

namespace PhosphorPlacementSettings {

const QHash<QString, QSet<QString>>& pageGroupChildren()
{
    // Single source of truth: parent name → set of leaf child page
    // names. Used by `isPageDirty` to propagate dirty state from a
    // leaf to any group it belongs to. Covers parents at every level.
    // Top-level categories: placement, appearance, and the standalone
    // workspaces drill-in parent (where the host has dynamic workspaces). Mid-level
    // virtual parents nested beneath them: snapping, tiling and scrolling under
    // placement; animations, decorations and overlays under appearance, each of
    // those three also a map key in its own right and not only a component of
    // appearance; animations-transitions, animations-motion and
    // animations-library under animations; decorations-surfaces and
    // decorations-library under decorations; overlays-library under overlays.
    // Then the three *-cat collapsible headers
    // (snapping-config-cat, tiling-config-cat, scrolling-config-cat). Their children don't share their
    // name prefix, so the explicit set sidesteps the asymmetry between a
    // prefix-walk and a direct membership lookup.
    //
    // The "animations" entry is built at static-init by unioning the
    // virtual sub-buckets (`animations-transitions`, `animations-motion`,
    // `animations-library`) with the leaves that hang directly off
    // `animations` (simple and general).
    // Without this, a future leaf added to a virtual parent only would
    // silently miss the top-level dirty propagation.
    //
    // Keep the per-group leaf lists in sync with the `Parent` of each page
    // in the metadata of the module (module/placement-module.json). That
    // metadata is the registry's source of truth for the page tree. This
    // static map exists because `isPageDirty()` is a hot path. A per-call
    // walk over `m_app->registry()` to derive the parent→leaf mapping would
    // scan every page again on every dirty check.
    // The sidebar of the host reads the tree from the registry itself.
    static const QSet<QString> kAnimationsTransitionsChildren{
        QStringLiteral("animations-windows"), QStringLiteral("animations-osds"), QStringLiteral("animations-overlays"),
        QStringLiteral("animations-desktops"), QStringLiteral("animations-shell")};
    static const QSet<QString> kAnimationsMotionChildren{
        QStringLiteral("animations-window-motion"), QStringLiteral("animations-window-dragging"),
        QStringLiteral("animations-side-panels"),   QStringLiteral("animations-widgets"),
        QStringLiteral("animations-editor"),        QStringLiteral("animations-scrolling")};
    static const QSet<QString> kAnimationsLibraryChildren{QStringLiteral("animations-presets"),
                                                          QStringLiteral("animations-motionsets"),
                                                          QStringLiteral("animations-shaders")};
    static const QSet<QString> kAnimationsDirectChildren{QStringLiteral("animations-simple"),
                                                         QStringLiteral("animations-general")};
    static const QSet<QString> kAnimationsAllLeaves = kAnimationsDirectChildren + kAnimationsTransitionsChildren
        + kAnimationsMotionChildren + kAnimationsLibraryChildren;
    // Decoration drill-down: Surfaces / Library sub-buckets, mirroring
    // animations. decorations-shaders is a read-only browser; like
    // animations-shaders it still rides the shared decoration domain (see
    // isDecorationPage), so it reports the tree's dirty state and its kebab
    // Reset/Discard act on the whole tree (the shared-domain semantics, not a
    // per-page edit surface).
    static const QSet<QString> kDecorationSurfacesChildren{
        QStringLiteral("decorations-windows"), QStringLiteral("decorations-osds"),
        QStringLiteral("decorations-popups"),  QStringLiteral("decorations-shell"),
        QStringLiteral("decorations-pointer"),
    };
    static const QSet<QString> kDecorationLibraryChildren{QStringLiteral("decorations-sets"),
                                                          QStringLiteral("decorations-shaders")};
    // Decoration → General is the window-appearance page (its historical id).
    static const QSet<QString> kDecorationDirectChildren{QStringLiteral("window-appearance")};
    static const QSet<QString> kDecorationAllLeaves =
        kDecorationDirectChildren + kDecorationSurfacesChildren + kDecorationLibraryChildren;
    // Overlays drill-down: a Library sub-bucket holding the saved sets and the
    // pack browser, mirroring decorations. The two direct children are the
    // config pages: the overlay's look, and which shader each layout draws.
    //
    // overlays-sets is deliberately ABSENT from these sets, like the per-mode
    // library pages below: its files are written immediately and it owns no
    // config key, so it can never be dirty and listing it would only add a dead
    // hop to the hot isPageDirty walk. Applying a set writes the assignments
    // key, and overlays-assignments reports that. overlays-shaders is the pack
    // browser and owns no config either, but it is listed because it is this
    // category's registered page.
    static const QSet<QString> kOverlaysLibraryChildren{QStringLiteral("overlays-shaders")};
    static const QSet<QString> kOverlaysDirectChildren{QStringLiteral("overlays-appearance"),
                                                       QStringLiteral("overlays-assignments")};
    static const QSet<QString> kOverlaysAllLeaves = kOverlaysDirectChildren + kOverlaysLibraryChildren;
    // Mid-level *-cat collapsible category headers under the snapping /
    // tiling drill-down parents. The sidebar shows these as collapsible
    // section headers. When a header is COLLAPSED, the sidebar asks whether
    // it is dirty (isPageDirty(<*-cat>)) to decide whether to light the
    // badge. Without these entries that lookup would always
    // return false even when a leaf inside the collapsed section is
    // dirty (mirrors the snapping/tiling parent entries above, just one
    // level deeper). Keep in sync with the *-cat groups of the metadata of
    // the module (module/placement-module.json).
    // (Snapping's Overlay category is gone: its Appearance leaf became the
    // Overlays entry under Appearance, and its Behavior leaf is a standalone
    // top leaf under "snapping" now that it is the only one left.)
    static const QString kSnappingOverlayBehavior = QStringLiteral("snapping-overlay-behavior");
    // Zone Selector and Window are standalone top leaves under "snapping" (no
    // category split), folded directly into the parent sets below. The window
    // border / title-bar appearance moved to the shared top-level Window
    // Appearance page, so Snapping → Window is just the Behavior leaf now.
    static const QString kSnappingSimple = QStringLiteral("snapping-simple");
    // The per-mode library pages (snapping-layouts / tiling-library /
    // scrolling-templates) are deliberately ABSENT from these sets: they are
    // never dirty (isLibraryPage: their stores write immediately, and the
    // set-as-default config write is attributed to the key's owner page via
    // the context menu's external-edit envelope), so including them would only
    // add dead hops to the hot isPageDirty group walk.
    static const QString kSnappingZoneSelector = QStringLiteral("snapping-zoneselector");
    static const QString kSnappingWindowBehavior = QStringLiteral("snapping-window-behavior");
    static const QSet<QString> kSnappingConfigChildren{
        QStringLiteral("snapping-ordering"),
        QStringLiteral("snapping-shortcuts"),
    };
    static const QSet<QString> kSnappingAllLeaves =
        QSet<QString>{kSnappingSimple, kSnappingZoneSelector, kSnappingWindowBehavior, kSnappingOverlayBehavior}
        + kSnappingConfigChildren;
    // Window (Behavior) and Algorithm are standalone top leaves under "tiling"
    // (no category), so they fold directly into the tiling/placement parent
    // sets below. The window border / title-bar appearance moved to the shared
    // top-level Window Appearance page.
    static const QString kTilingSimple = QStringLiteral("tiling-simple");
    static const QString kTilingBehavior = QStringLiteral("tiling-behavior");
    static const QString kTilingAlgorithm = QStringLiteral("tiling-algorithm");
    static const QSet<QString> kTilingConfigChildren{
        QStringLiteral("tiling-ordering"),
        QStringLiteral("tiling-shortcuts"),
    };
    static const QSet<QString> kTilingAllLeaves =
        QSet<QString>{kTilingSimple, kTilingBehavior, kTilingAlgorithm} + kTilingConfigChildren;
    // The scrolling section's leaves; the peer of the two sets above.
    static const QString kScrollingSimple = QStringLiteral("scrolling-simple");
    static const QString kScrollingColumns = QStringLiteral("scrolling-columns");
    static const QString kScrollingTabs = QStringLiteral("scrolling-tabs");
    static const QString kScrollingWindow = QStringLiteral("scrolling-window");
    static const QString kScrollingZoneSelector = QStringLiteral("scrolling-zoneselector");
    static const QSet<QString> kScrollingConfigChildren{
        QStringLiteral("scrolling-ordering"),
        QStringLiteral("scrolling-shortcuts"),
    };
    static const QSet<QString> kScrollingAllLeaves =
        QSet<QString>{kScrollingSimple, kScrollingColumns, kScrollingTabs, kScrollingWindow, kScrollingZoneSelector}
        + kScrollingConfigChildren;
    static const QSet<QString> kWorkspacesLeaves{
        QStringLiteral("workspaces-behavior"),
        QStringLiteral("workspaces-named"),
        QStringLiteral("workspaces-shortcuts"),
    };
    static const QHash<QString, QSet<QString>> groups = [] {
        QHash<QString, QSet<QString>> parents{
            {QStringLiteral("snapping"), kSnappingAllLeaves},
            {QStringLiteral("tiling"), kTilingAllLeaves},
            {QStringLiteral("scrolling"), kScrollingAllLeaves},
            // "placement" is the inline-collapsible parent of the three placement
            // modes and the shared Gestures leaf. When collapsed its dirty badge
            // must light if any child leaf is dirty.
            {QStringLiteral("placement"),
             kSnappingAllLeaves + kTilingAllLeaves + kScrollingAllLeaves + QSet<QString>{QStringLiteral("gestures")}},
            {QStringLiteral("snapping-config-cat"), kSnappingConfigChildren},
            {QStringLiteral("tiling-config-cat"), kTilingConfigChildren},
            {QStringLiteral("scrolling-config-cat"), kScrollingConfigChildren},
            {QStringLiteral("animations"), kAnimationsAllLeaves},
            {QStringLiteral("animations-transitions"), kAnimationsTransitionsChildren},
            {QStringLiteral("animations-motion"), kAnimationsMotionChildren},
            {QStringLiteral("decorations-surfaces"), kDecorationSurfacesChildren},
            {QStringLiteral("decorations-library"), kDecorationLibraryChildren},
            {QStringLiteral("animations-library"), kAnimationsLibraryChildren},
            // "appearance" wraps the Animations, Decoration and Overlays trees (the
            // window-appearance page rides kDecorationAllLeaves as Decoration →
            // General); its collapsed badge lights if any of them is dirty.
            {QStringLiteral("appearance"), kAnimationsAllLeaves + kDecorationAllLeaves + kOverlaysAllLeaves},
            {QStringLiteral("decorations"), kDecorationAllLeaves},
            {QStringLiteral("overlays"), kOverlaysAllLeaves},
            {QStringLiteral("overlays-library"), kOverlaysLibraryChildren},
            // No "rules" or "virtualscreens" entries. Both are top-level
            // leaves, so their dirty state propagates without a parent-bucket
            // intermediary.
        };
        // The dynamic-workspaces pages exist only where the host has the
        // feature (PlacementSettingsHost::supportsDynamicWorkspaces or the
        // resolved host descriptor's dynamic-workspaces capability).
        return parents;
    }();
    static const QHash<QString, QSet<QString>> groupsWithWorkspaces = [] {
        auto parents = groups;
        parents.insert(QStringLiteral("workspaces"), kWorkspacesLeaves);
        return parents;
    }();
    return PhosphorPlacementControlCore::PlacementControlSession::activeSupportsDynamicWorkspaces()
        ? groupsWithWorkspaces
        : groups;
}

const QHash<QString, Settings::ConfigKeyList>& pageOwnedConfigKeys()
{
    // Per-page config-key manifest driving the breadcrumb kebab's Reset /
    // Discard actions. Each leaf lists the (group, key) pairs it edits; a
    // per-page Reset writes each key's schema default and a per-page Discard
    // reverts each to the committed baseline (see Settings::resetKeys /
    // discardKeys). ALWAYS express keys through ConfigDefaults accessors, never
    // inline literals (CLAUDE.md). The pairs mirror the store-backed getters,
    // which live in the Settings of the engine runtime.
    //
    // INVARIANTS (guarded by test_page_owned_config_keys, which links this TU
    // directly): every pair must be a schema-declared key, and no
    // key may be owned by two pages (a shared key would let one page's Discard
    // revert another page's edit). When adding a page, copy the (group, key)
    // accessors verbatim from that page's getter in config/settings/*.cpp.
    //
    // Scope: config-store-backed settings pages. The Rules page (separate rule store),
    // the Profiles page (its own file store; the staged active pointer reverts
    // through ProfilePageController's StagingDomain, and the config a profile
    // stages reverts through whichever surface owns each key: the manifest
    // pages here, or their own staged machinery for the special surfaces,
    // e.g. animation, decoration, ordering, shortcuts and virtual screens),
    // the per-mode library pages (separate stores, never dirty, see
    // isLibraryPage; their families' default keys are owned by
    // snapping-window-behavior / tiling-algorithm / scrolling-columns below),
    // the controller-mediated ordering pages and per-mode Quick Shortcuts
    // pages (the Workspaces Quick Shortcuts page holds config keys and IS
    // listed below), the Animations tree, and the Decoration pages (whose leaves
    // SHARE the one DecorationProfileTree key, and the one-owner invariant above
    // forbids listing a shared key here) are deliberately absent because they
    // revert through their own machinery (the special-case branches in
    // reset/discardPage), not because Reset/Discard is unsupported.
    // pageSupportsReset returns true for everything except the read/browse pages
    // with no revertible config state. The condensed SimpleOnly pages
    // (tiling-simple / snapping-simple / scrolling-simple) are also absent: they
    // surface keys OWNED by their backing advanced pages, so listing them here
    // would break the one-owner invariant. Their dirty/Reset/Discard delegate
    // through simplePageBackingPages() instead. The Windows appearance page IS
    // config-backed (Windows.* + Gaps.*), so it lists its owned keys here.
    static const QHash<QString, Settings::ConfigKeyList> manifest = [] {
        QHash<QString, Settings::ConfigKeyList> owned{
            // General: shader effects, the audio spectrum, the layout assignment switch, the OSD card and the
            // minimum window size. The OSD keys share snappingEffectsGroup with
            // the appearance page's showNumbers/flashOnSwitch keys but are
            // distinct keys, so the one-owner invariant holds.
            {QStringLiteral("general"), PhosphorControl::configKeys(generalPageEntries())},
            // The keys of a ConfigPage come from its page data. The data of
            // Snapping > Overlay holds the enable switch of the mode
            // (Snapping.enabled): the page owns it so that a pending flip of the
            // sidebar toggle takes part in the dirty mark and in Discard, and
            // resetExemptModeEnableKeys() keeps it out of per-page Reset.
            // kModeEnableOwners in the sibling _pagestate.cpp names this page and
            // must agree. Each trigger list belongs to the page that shows its
            // picker.
            {QStringLiteral("snapping-overlay-behavior"),
             PhosphorControl::configKeys(snappingOverlayBehaviorPageEntries())},
            {QStringLiteral("overlays-appearance"), PhosphorControl::configKeys(overlaysAppearancePageEntries())},
            // The whole OverlayShaderTree blob (baseline + per-layout overrides)
            // is one key, owned solely by this page. The browser leaf
            // (overlays-shaders) edits no config.
            {QStringLiteral("overlays-assignments"), PhosphorControl::configKeys(overlaysAssignmentsPageEntries())},
            {QStringLiteral("snapping-zoneselector"), PhosphorControl::configKeys(snappingZoneSelectorPageEntries())},
            {QStringLiteral("scrolling-zoneselector"), PhosphorControl::configKeys(scrollingZoneSelectorPageEntries())},
            // The data of Snapping > Window holds the default snapping layout,
            // which a layout card on Snapping > Layouts sets. The page owns it for
            // dirty, save and Discard, and resetExemptDefaultSelectionKeys() keeps
            // it out of per-page Reset.
            {QStringLiteral("snapping-window-behavior"),
             PhosphorControl::configKeys(snappingWindowBehaviorPageEntries())},
            {QStringLiteral("tiling-behavior"), PhosphorControl::configKeys(tilingBehaviorPageEntries())},
            {QStringLiteral("tiling-algorithm"), PhosphorControl::configKeys(tilingAlgorithmPageEntries())},
            // The three advanced scrolling leaves split the former single page's
            // keys by concern; the one-owner invariant holds per (group, key).
            // The master switch (Scrolling.enabled) is owned by scrolling-columns
            // under the same ownership/exemption contract the
            // snapping-overlay-behavior entry documents, and so is the default
            // template (resetExemptDefaultSelectionKeys).
            //
            // The keys of a ConfigPage come from its page data. Only the GLOBAL
            // Scrolling.* keys are listed. The per-monitor overrides of the New
            // columns card are in the per-screen scrolling store, not in flat
            // config keys, so they are NOT part of this page's per-page
            // dirty/Reset/Discard. The scope chip of the card clears them (the
            // "sizing" section of the scrolling overrides part), and the global
            // footer Save/Discard handles them via the per-screen save path. The
            // Strip direction card on the Window page clears the axis section
            // alone.
            {QStringLiteral("scrolling-columns"), PhosphorControl::configKeys(scrollingColumnsPageEntries())},
            // The Tabs leaf owns the whole Scrolling.TabIndicator subtree and
            // nothing else, so its per-page Reset covers the indicator's
            // visibility, layout and colors together rather than leaving a third
            // of it behind. Its data lists every key of the subtree for that reason;
            // the one-owner invariant holds because no other page OWNS the group.
            // ScrollingSimplePage surfaces three of these keys, but a simple page
            // carries no pageOwnedConfigKeys entry of its own. It delegates
            // through simplePageBackingPages, so ownership stays here.
            {QStringLiteral("scrolling-tabs"), PhosphorControl::configKeys(scrollingTabsPageEntries())},
            // The keys of a ConfigPage come from its page data. As on
            // scrolling-columns, only the GLOBAL Scrolling.* keys are listed. The
            // Strip direction card's per-monitor override lives in the per-screen
            // scrolling store rather than in a flat config key, so it is NOT part
            // of this page's per-page dirty/Reset/Discard. It is cleared through
            // that card's own scope chip (the "axis" section of the scrolling
            // overrides part), and the global footer Save/Discard handles it via
            // the per-screen save path.
            {QStringLiteral("scrolling-window"), PhosphorControl::configKeys(scrollingWindowPageEntries())},
            // Only the GLOBAL Windows.* / Gaps.* keys are listed. Per-monitor gap
            // overrides live in the per-screen autotile store (AutotileScreen:*), not
            // in flat config keys, so (like the Tiling Algorithm page's per-monitor
            // split/master/max overrides) they are NOT part of this page's per-page
            // dirty/Reset/Discard. Per-monitor gaps are reset through the Gaps card's
            // scope chip (the "gap" section of the autotile overrides part), matching
            // the established per-monitor-override UX; the global footer Save/Discard
            // handles them via the per-screen save path.
            {QStringLiteral("window-appearance"), PhosphorControl::configKeys(windowAppearancePageEntries())},
            // The keys of a ConfigPage come from its page data.
            {QStringLiteral("editor"), PhosphorControl::configKeys(editorPageEntries())},
            {QStringLiteral("gestures"), PhosphorControl::configKeys(gesturesPageEntries())},
        };
        // The dynamic-workspaces pages exist only where the host has the
        // feature. Their schema rows stay declared for every host, but no
        // page shows them for a host without it.
        return owned;
    }();
    static const QHash<QString, Settings::ConfigKeyList> manifestWithWorkspaces = [] {
        auto owned = manifest;
        owned.insert(QStringLiteral("workspaces-behavior"),
                     PhosphorControl::configKeys(workspacesBehaviorPageEntries()));
        owned.insert(QStringLiteral("workspaces-named"), PhosphorControl::configKeys(workspacesNamedPageEntries()));
        owned.insert(QStringLiteral("workspaces-shortcuts"),
                     PhosphorControl::configKeys(workspacesShortcutsPageEntries()));
        return owned;
    }();
    return PhosphorPlacementControlCore::PlacementControlSession::activeSupportsDynamicWorkspaces()
        ? manifestWithWorkspaces
        : manifest;
}

const Settings::ConfigKeyList& resetExemptModeEnableKeys()
{
    // The feature enable master switches behind a sidebar toggle. Owned by
    // their feature's main page (see the snapping-overlay-behavior manifest
    // comment) so pending sidebar flips participate in dirty/save/discard, but
    // EXEMPT from per-page Reset: "reset this page to defaults" must not switch
    // the feature itself off or on. resetPage() filters these out of the
    // manifest list it hands Settings::resetKeys.
    //
    // The three placement modes key off their mode ROOT group. Dynamic
    // workspaces is the outlier: it has no root group of its own, so its
    // enable lives in Workspaces.Behavior alongside that page's other keys,
    // and the workspaces-behavior manifest owns it. Without the entry here a
    // Reset on Workspaces → Behavior would turn the whole feature off.
    using CD = ConfigDefaults;
    static const Settings::ConfigKeyList keys = {
        {CD::snappingGroup(), CD::enabledKey()},
        {CD::tilingGroup(), CD::enabledKey()},
        {CD::scrollingGroup(), CD::enabledKey()},
    };
    static const Settings::ConfigKeyList keysWithWorkspaces = {
        {CD::snappingGroup(), CD::enabledKey()},
        {CD::tilingGroup(), CD::enabledKey()},
        {CD::scrollingGroup(), CD::enabledKey()},
        {CD::workspacesBehaviorGroup(), CD::enabledKey()},
    };
    return PhosphorPlacementControlCore::PlacementControlSession::activeSupportsDynamicWorkspaces() ? keysWithWorkspaces
                                                                                                    : keys;
}

const QHash<QString, QStringList>& simplePageBackingPages()
{
    // The condensed SimpleOnly pages host cards whose config keys are owned
    // by the advanced pages listed here. snapping-simple surfaces the drag
    // triggers and the zone-span card from Overlay → Behavior, plus Snap
    // Assist, the whole window-handling card and focus from Window →
    // Behavior. tiling-simple surfaces the algorithm picker and its
    // per-algorithm slots from Algorithm, plus the whole window-handling
    // card (placement, drag and overflow behavior, sticky handling, smart
    // gaps, restore-on-login) and focus from Window. scrolling-simple surfaces
    // the default column width from Columns, the tab indicator's enable /
    // style / position from Tabs, plus the Strip direction card, view
    // centering and the whole window-handling and focus cards from Window.
    // They deliberately have NO pageOwnedConfigKeys
    // entry (the one-owner invariant there forbids listing a key twice),
    // so dirtiness, Reset, and Discard delegate through this map instead.
    // Neither selector page (snapping-zoneselector, scrolling-zoneselector)
    // backs a simple page ON PURPOSE: the drag popups are advanced-tier
    // surfaces in both families, so Simple mode carries no card for them.
    // animations-simple is absent: it rides the shared animation staging
    // domain like every other animation leaf.
    //
    // INVARIANT: this map must be ACYCLIC, one level deep: no backing VALUE
    // may itself be a backing KEY. resetPage and discardPage delegate a simple
    // page to its backing pages by recursing on themselves, so a value that is
    // also a key would recurse forever and blow the stack. The values are
    // advanced leaves and the keys are condensed simple pages, which is why
    // the two sets are disjoint today, but nothing about the declaration
    // enforces that on its own.
    static const QHash<QString, QStringList> backing{
        {QStringLiteral("snapping-simple"),
         {QStringLiteral("snapping-overlay-behavior"), QStringLiteral("snapping-window-behavior")}},
        {QStringLiteral("tiling-simple"), {QStringLiteral("tiling-behavior"), QStringLiteral("tiling-algorithm")}},
        {QStringLiteral("scrolling-simple"),
         {QStringLiteral("scrolling-columns"), QStringLiteral("scrolling-tabs"), QStringLiteral("scrolling-window")}},
    };
    // Checked once at first call, in debug AND release: the assert names the
    // offending page for a developer, and resetPage / discardPage additionally
    // skip any such value so a release build breaks the recursion instead of
    // overflowing the stack.
    static const bool acyclic = [] {
        for (auto it = backing.constBegin(); it != backing.constEnd(); ++it) {
            for (const QString& value : it.value()) {
                if (backing.contains(value)) {
                    qCWarning(PhosphorPlacementSettings::lcCore)
                        << "simplePageBackingPages: backing page" << value << "of" << it.key()
                        << "is itself a backing key — the delegation recursion would not terminate";
                    return false;
                }
            }
        }
        return true;
    }();
    Q_ASSERT_X(acyclic, "simplePageBackingPages",
               "A backing page is itself a backing key; the Reset/Discard delegation would recurse forever.");
    Q_UNUSED(acyclic)
    return backing;
}

const Settings::ConfigKeyList& resetExemptDefaultSelectionKeys()
{
    // The two cross-page default selections. Owned by snapping-window-behavior
    // and scrolling-columns (see their manifest comments) so the library
    // pages' set-as-default writes participate in value-based dirtiness and
    // per-page Discard, but EXEMPT from per-page Reset: neither owner page
    // shows an editor row for its key, so "reset this page to defaults" must
    // not wipe a selection made somewhere else. The tiling default is
    // deliberately NOT here. The Algorithm page carries a real picker for it,
    // so its Reset is honest. Same contract shape as
    // resetExemptModeEnableKeys() above; resetPage() strips both lists.
    using CD = ConfigDefaults;
    static const Settings::ConfigKeyList keys = {
        {CD::snappingBehaviorWindowHandlingGroup(), CD::defaultLayoutIdKey()},
        {CD::scrollingGroup(), CD::defaultTemplateKey()},
    };
    return keys;
}

const QSet<QString>& validPageNames()
{
    // Keep in sync with the pages of the metadata of the module
    // (module/placement-module.json). Every entry here must resolve to a
    // registered page, otherwise external --page invocations and sidebar
    // navigation will silently fall through to the default page.
    static const QSet<QString> pages = [] {
        QSet<QString> names{
            QStringLiteral("overview"),
            QStringLiteral("snapping-simple"),
            QStringLiteral("snapping-layouts"),
            QStringLiteral("snapping-overlay-behavior"),
            QStringLiteral("overlays-appearance"),
            QStringLiteral("snapping-zoneselector"),
            QStringLiteral("snapping-window-behavior"),
            QStringLiteral("overlays-assignments"),
            QStringLiteral("overlays-sets"),
            QStringLiteral("overlays-shaders"),
            QStringLiteral("snapping-shortcuts"),
            QStringLiteral("tiling-simple"),
            QStringLiteral("tiling-library"),
            QStringLiteral("tiling-behavior"),
            QStringLiteral("tiling-algorithm"),
            QStringLiteral("tiling-shortcuts"),
            QStringLiteral("scrolling-simple"),
            QStringLiteral("scrolling-templates"),
            QStringLiteral("scrolling-columns"),
            QStringLiteral("scrolling-tabs"),
            QStringLiteral("scrolling-window"),
            QStringLiteral("scrolling-shortcuts"),
            QStringLiteral("scrolling-zoneselector"),
            QStringLiteral("snapping-ordering"),
            QStringLiteral("tiling-ordering"),
            QStringLiteral("scrolling-ordering"),
            QStringLiteral("gestures"),
            QStringLiteral("window-appearance"),
            QStringLiteral("decorations-windows"),
            QStringLiteral("decorations-osds"),
            QStringLiteral("decorations-popups"),
            QStringLiteral("decorations-shell"),
            QStringLiteral("decorations-pointer"),
            QStringLiteral("decorations-sets"),
            QStringLiteral("decorations-shaders"),
            QStringLiteral("rules"),
            QStringLiteral("profiles"),
            QStringLiteral("editor"),
            QStringLiteral("general"),
            QStringLiteral("about"),
            QStringLiteral("virtualscreens"),
            QStringLiteral("animations-simple"),
            QStringLiteral("animations-general"),
            QStringLiteral("animations-windows"),
            QStringLiteral("animations-osds"),
            QStringLiteral("animations-overlays"),
            QStringLiteral("animations-desktops"),
            QStringLiteral("animations-shell"),
            QStringLiteral("animations-editor"),
            QStringLiteral("animations-window-motion"),
            QStringLiteral("animations-window-dragging"),
            QStringLiteral("animations-scrolling"),
            QStringLiteral("animations-side-panels"),
            QStringLiteral("animations-widgets"),
            QStringLiteral("animations-presets"),
            QStringLiteral("animations-motionsets"),
            QStringLiteral("animations-shaders"),
        };
        // Registered only where the host has dynamic workspaces.
        return names;
    }();
    static const QSet<QString> pagesWithWorkspaces = [] {
        auto names = pages;
        names.insert(QStringLiteral("workspaces-behavior"));
        names.insert(QStringLiteral("workspaces-named"));
        names.insert(QStringLiteral("workspaces-shortcuts"));
        return names;
    }();
    return PhosphorPlacementControlCore::PlacementControlSession::activeSupportsDynamicWorkspaces()
        ? pagesWithWorkspaces
        : pages;
}

} // namespace PhosphorPlacementSettings
