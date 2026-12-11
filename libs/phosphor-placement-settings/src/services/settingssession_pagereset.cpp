// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Per-page Reset and Discard of SettingsSession:
//   * pageSupportsReset / pageSupportsDiscard: which kebab items to offer
//   * resetPage:     write schema defaults for the page's owned state
//   * discardPage:   drop the page's staged edits back to the baseline
//
// settingssession_pagestate.cpp answers "what is dirty", this file answers
// "put this one page back". The page-class predicates and shared-domain key
// lists both halves need live in pages/pagekeys.h.

#include "settingssession.h"
#include "placementsettingsnamespace.h"

#include "pages/animationpagescope.h"
#include "pages/decorationpagescope.h"
#include "utils/dbusutils.h"
#include "pages/animationspagecontroller.h"
#include "pages/placementorder.h"
#include "pages/virtualscreenstaging.h"
#include "services/externaleditscope.h"
#include "services/pageregistry.h"
#include "services/stagingservice.h"
#include "pages/pagekeys.h"
#include "pages/pagetopology.h"

#include <PhosphorEngineRuntime/Logging.h>

#include <PhosphorAnimation/ShaderProfileTree.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorSurface/DecorationProfileTree.h>

#include <QDBusArgument>
#include <QDebug>
#include <QSet>
#include <QStringList>
#include <QVariant>

namespace PhosphorPlacementSettings {

namespace {

// Reset/Discard-only helpers: nothing outside this TU uses them, so internal
// linkage is the right default. (orderingPageKind / isShortcutsPage / ScopedFlag
// are NOT here: they live in pages/pagekeys.h so the dirty check,
// the reset and the discard read one definition.)

// The animation shader tree and the decoration profile tree are unrelated types
// with the same override vocabulary (overriddenPaths / hasOverride /
// directOverride / setOverride / clearOverride), and Reset and Discard walk both
// the same way. The two walks are templates over the tree type plus an in-scope
// predicate so a surface-scoping rule can never be right on one domain and wrong
// on the other.

// Reset: clear every override whose path is in scope. Returns whether anything
// went, i.e. whether the caller must write the tree back.
template<typename Tree, typename InScope>
bool clearOverridesInScope(Tree& tree, InScope&& inScope)
{
    // overriddenPaths() returns a copy, so clearing during the walk is safe.
    bool changed = false;
    const QStringList paths = tree.overriddenPaths();
    for (const QString& path : paths) {
        if (inScope(path) && tree.clearOverride(path)) {
            changed = true;
        }
    }
    return changed;
}

// Discard: restore every in-scope path of `current` to its baseline value
// (re-added, changed, or cleared). Walks the UNION of both trees' overridden paths
// so a path present in only one (a staged add, or a baseline override the user
// cleared) is reconciled in the right direction. Out-of-scope paths keep their
// staged edits. Returns whether anything changed.
template<typename Tree, typename InScope>
bool restoreScopeToBaseline(Tree& current, const Tree& baseline, InScope&& inScope)
{
    QSet<QString> paths;
    for (const QString& p : current.overriddenPaths()) {
        if (inScope(p)) {
            paths.insert(p);
        }
    }
    for (const QString& p : baseline.overriddenPaths()) {
        if (inScope(p)) {
            paths.insert(p);
        }
    }
    bool changed = false;
    for (const QString& path : paths) {
        if (baseline.hasOverride(path)) {
            const auto committed = baseline.directOverride(path);
            if (!current.hasOverride(path) || current.directOverride(path) != committed) {
                current.setOverride(path, committed);
                changed = true;
            }
        } else if (current.clearOverride(path)) {
            changed = true;
        }
    }
    return changed;
}

} // namespace

bool SettingsSession::pageSupportsReset(const QString& page) const
{
    // Config-manifest pages write schema defaults (this includes the Windows
    // appearance page, whose Windows.* + Gaps.* keys are in the manifest); ordering
    // pages drop the custom order; shortcuts pages unassign every quick slot; the
    // virtual screens page unsplits every monitor; animation pages clear every
    // per-event override and reset the animation config keys; decoration surface
    // pages clear their own root subtree of the DecorationProfileTree (the
    // sets/shaders leaves the whole key).
    //
    // The condensed simple pages delegate to their backing advanced pages,
    // which resets those pages' FULL key sets, deliberately wider than the
    // subset the simple page displays. Narrowing is not expressible: the
    // per-algorithm tuning the tiling simple page edits lives in ONE blob key
    // (Tiling.Algorithm/perAlgorithmSettings) that also carries master count
    // and custom script params. "Reset this page" in simple mode therefore
    // means "reset this whole feature area", which is the honest reading of a
    // page that IS the feature area in that mode.
    //
    // Parent categories too, PLUS the leaves. This is the single predicate for
    // both kebab actions. pageSupportsDiscard delegates straight to it.
    // Reset is invoked with activeDirtyScope (ConfigPage::resetToDefaults), which
    // hoists a condensed page to its group, so "snapping" / "tiling" arrive here
    // and resetPage has a parent-category branch that resets the group's
    // resettable leaves. Without this the kebab's Reset item would hide in
    // simple mode (the scope is a group id no leaf branch accepts) and the badge
    // the group carries could never be cleared by Reset.
    return pageOwnedConfigKeys().contains(page) || simplePageBackingPages().contains(page)
        || orderingPageKind(page) != OrderingPageKind::None || isShortcutsPage(page)
        || page == QLatin1String("virtualscreens") || isAnimationPage(page) || isDecorationPage(page)
        || pageGroupChildren().contains(page);
}

bool SettingsSession::pageSupportsDiscard(const QString& page) const
{
    // Discard accepts exactly what Reset does: every resettable leaf PLUS the
    // parent categories. Both resetPage and discardPage now have a
    // parent-category branch (the sidebar's section-disable confirm and the
    // simple-mode kebab pass "snapping" / "tiling" / "animations" via
    // activeDirtyScope), and pageSupportsReset already returns true for every
    // pageGroupChildren() key, so the two predicates are identical. Kept as its
    // own function for call-site clarity and so a leaf that ever becomes
    // discardable-but-not-resettable has an obvious place to diverge.
    return pageSupportsReset(page);
}

bool SettingsSession::stageQuickSlotClears(int wireMode, bool& stagedAny)
{
    stagedAny = false;
    // Fetch the whole map in ONE D-Bus call. The per-slot accessors fall through
    // to the daemon for any slot with no staged value, so a per-slot loop would
    // block the GUI thread on up to nine sequential round-trips. And an
    // all-default page would pay all nine to stage nothing.
    const QDBusMessage slotsReply =
        DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::LayoutRegistry),
                               QStringLiteral("getAllQuickLayoutSlots"), {wireMode});
    if (slotsReply.type() != QDBusMessage::ReplyMessage) {
        // An error map is indistinguishable from "all slots already unassigned",
        // so falling through would stage nothing, reconcile the page CLEAN, and
        // look exactly like a successful reset of a page that had no
        // assignments. Report the refusal instead, and let the caller word it.
        qCWarning(PhosphorPlacementSettings::lcCore)
            << "stageQuickSlotClears: could not read quick layout slots from the daemon:" << slotsReply.errorMessage();
        return false;
    }
    // a{sv} arrives as a QDBusArgument, and QVariant::toMap() on one yields an
    // EMPTY map, indistinguishable from "every slot already unassigned", which
    // would stage nothing and reconcile the page clean. qdbus_cast demarshals it
    // and degrades to qvariant_cast when the argument is already a QVariantMap
    // (an in-process caller that never crossed the bus).
    const QVariantMap allSlots = qdbus_cast<QVariantMap>(slotsReply.arguments().value(0));
    for (int slot = 1; slot <= QUICK_LAYOUT_SLOT_COUNT; ++slot) {
        // Staged value wins over the daemon's, matching the per-slot accessors'
        // precedence.
        QString current;
        if (!m_s.staging->stagedQuickSlot(wireMode, slot, current))
            current = allSlots.value(QString::number(slot)).toString();
        // An already-empty slot needs no change, so resetting an all-default
        // page stages nothing (the page stays clean) and Save flushes no no-op
        // clears.
        if (current.isEmpty())
            continue;
        m_s.staging->stageQuickSlot(wireMode, slot, QString());
        stagedAny = true;
    }
    return true;
}

void SettingsSession::resetPage(const QString& page)
{
    // Manifest-owned pages FIRST, mirroring isPageDirty and discardPage. A page
    // can belong to a shared-domain GROUP (animations / decorations) yet own its
    // own config keys: window-appearance is a decorations-group child, so
    // isDecorationPage(page) is true, but its Windows.* / Gaps.* keys live in
    // the manifest. Checking the shared-domain branches first would reset the
    // whole DecorationProfileTree instead of the page's own keys, and since
    // isPageDirty and discardPage both route window-appearance through its
    // manifest, Reset must too or the three disagree.
    //
    // The WHOLE branch order below matches isPageDirty and discardPage, not just
    // this first test: manifest, backing pages, ordering, shortcuts, virtual
    // screens, animation, decoration, parent-category group. Any page matching two branches must reach
    // the same one in all three, so the three are written to be diffed against
    // each other. Add a branch to one, add it in the same position in the others.
    {
        const auto& manifest = pageOwnedConfigKeys();
        const auto ownedIt = manifest.constFind(page);
        if (ownedIt != manifest.constEnd()) {
            // The feature enable switches are manifest-owned (for dirty/save/
            // discard) but a page Reset must not flip the feature itself; the
            // cross-page default selections are manifest-owned the same way
            // but set from the library pages, which the owner page shows no
            // row for. Strip both exemption lists before handing the list to
            // resetKeys.
            Settings::ConfigKeyList keys = *ownedIt;
            for (const Settings::ConfigKey& exempt : resetExemptModeEnableKeys()) {
                keys.removeAll(exempt);
            }
            for (const Settings::ConfigKey& exempt : resetExemptDefaultSelectionKeys()) {
                keys.removeAll(exempt);
            }
            // Suppress onSettingsPropertyChanged for the reset's NOTIFY storm;
            // reconcile `page`'s dirty state explicitly below.
            {
                const ScopedFlag loadingScope(m_loading);
                m_s.settings->resetKeys(keys);
            }
            reconcilePageDirty(page);
            return;
        }
    }

    // Condensed SimpleOnly pages own no keys. Reset delegates to each
    // backing advanced page in turn (each recursion reconciles itself, and
    // reconcilePageDirty cascades back to this page).
    {
        const auto& backing = simplePageBackingPages();
        const auto backingIt = backing.constFind(page);
        if (backingIt != backing.constEnd()) {
            const PageRegistry::BatchScope batch(*m_s.pages);
            for (const QString& backingPage : *backingIt) {
                // Release-build half of the acyclic invariant asserted at
                // simplePageBackingPages(): a backing page that is itself a
                // backing key would recurse back into this branch forever, so
                // skip it rather than overflow the stack.
                if (backing.contains(backingPage))
                    continue;
                resetPage(backingPage);
            }
            return;
        }
    }

    // Ordering pages: "reset to defaults" means dropping the custom order.
    // The order stages the empty (default) order, and its edited() signal
    // reconciles the page's dirty membership.
    if (PlacementOrder* order = placementOrderFor(page)) {
        order->reset();
        return;
    }

    // Quick Shortcuts: "reset to defaults" unassigns every slot (the default is
    // no assignment). Stage an empty id ONLY for slots that currently hold an
    // assignment. An already-empty slot needs no change, so resetting an
    // all-default page stages nothing (stays clean) and Save flushes no no-op
    // clears. quickLayoutSlotsChanged refreshes the slot cards.
    if (isShortcutsPage(page)) {
        bool staged = false;
        if (!stageQuickSlotClears(quickSlotModeForPage(page), staged)) {
            // Reconcile before leaving so a pre-existing stale dirty entry for
            // this page is cleaned on this exit too, matching every other path.
            reconcilePageDirty(page);
            Q_EMIT pageResetFailed(page, QString(ReasonDaemonUnreachable));
            return;
        }
        // Only when something actually changed: an all-default page stages
        // nothing, so firing the NOTIFY regardless would re-run every bound
        // slot card for no edit.
        if (staged)
            Q_EMIT quickLayoutSlotsChanged();
        reconcilePageDirty(page);
        return;
    }

    // Virtual Screens: "reset to defaults" unsplits every monitor. Drop any
    // in-progress split edits, then stage a removal for each physical screen
    // that currently HAS virtual screens (a >1-entry config). save() flushes
    // the removals to the daemon + Settings. dirtyPagesChanged (emitted below)
    // drives the page's _refreshConfig so the editor re-reads the reverted state.
    if (page == QLatin1String("virtualscreens")) {
        // Which screens are split comes from the persisted config, NOT from a
        // getVirtualScreenConfig() per screen. That loop was one blocking D-Bus
        // round-trip per monitor on the GUI thread, and worse, it could not
        // report a failure: the accessor returns an empty list both for "the
        // daemon did not answer" and for "this monitor is not split", so an
        // unreachable daemon staged zero removals and the page then reported
        // itself clean: a failed reset indistinguishable from a successful one.
        // The Settings map is local, is the same state save() writes back, and
        // has no failure mode to confuse with an empty result.
        m_s.virtualScreens->stageUnsplitAll(m_s.settings->virtualScreenConfigs());
        m_s.pages->syncDirtyMembership(page, m_s.virtualScreens->hasStaged());
        // Unconditional emit, deliberately against the emit-on-change rule (as
        // setPendingAnchor is, for the same kind of reason). The dirty-set
        // membership may well be unchanged, but clearVirtualScreenConfigs() +
        // the restaging above always change the STAGED state, and this page has
        // no NOTIFY of its own. dirtyPagesChanged is what drives its
        // _refreshConfig re-read. Gating on the membership flip would leave the
        // editor showing the pre-reset split whenever the page was already
        // dirty. If this page ever gains its own refresh signal, move the
        // re-read onto it and gate this emit.
        m_s.pages->announceDirtyPages();
        return;
    }

    // Animation pages: reset to defaults, scoped like the decoration domain
    // below. A SURFACE leaf clears its own event subtree, which is its
    // per-event timing-tree entries and its shader-tree overrides. It also
    // resets the config keys the page owns (animationPageConfigKeys), for
    // example the simple page's General keys. The other surfaces and the library stay untouched. General
    // resets only its config keys (enable, motion Profile and filtering). A
    // library leaf resets the whole tree (both per-event trees plus every
    // animation key). All staged like ordinary edits: the clears are config
    // writes the committed baseline still holds, so Discard restores them and
    // Save commits. Suppress onSettingsPropertyChanged during the reset;
    // reconcile the whole animation leaf set below (a scoped reset can flip a
    // sibling's badge, and any stale m_dirtyPages entry must clear too).
    if (isAnimationPage(page)) {
        const AnimationPageScope scope = animationPageScope(page);
        // Set when a file clear does not complete. The reconcile and the
        // pageResetFailed emit below both run AFTER the ScopedFlag closes on
        // every path, success or failure. Reconciling while m_loading is still
        // raised skips maybeDrainPendingExternalReload, so the two paths used to
        // differ for no reason.
        bool failed = false;
        {
            const ScopedFlag loadingScope(m_loading);
            if (scope.kind == AnimationPageScope::ConfigOnly) {
                m_s.settings->resetKeys(animationPageConfigKeys(page));
            } else if (scope.kind == AnimationPageScope::EventSubtree) {
                // Files first. -1 means the clear did not complete (refused
                // mid-discard, or a file could not be removed): leave the shader
                // tree and the page's own config keys un-reset so the page stays visibly
                // dirty for a retry rather than reporting a half-done reset as
                // clean, and tell the user why via pageResetFailed below.
                if (m_s.animations != nullptr
                    && m_s.animations->clearOverridesUnder(
                           animationScopedTimingPaths(scope, m_s.animations->storedTimingPaths()))
                        < 0) {
                    failed = true;
                }
                if (!failed) {
                    // Shader tree: clear only this scope's overrides (the stored
                    // default for an event subtree is "no overrides").
                    PhosphorAnimationShaders::ShaderProfileTree tree = m_s.settings->shaderProfileTree();
                    if (clearOverridesInScope(tree, [&scope](const QString& path) {
                            return animationPathInScope(path, scope);
                        })) {
                        m_s.settings->setShaderProfileTree(tree);
                    }
                    // A page that owns config keys resets them too. The simple
                    // page hosts the global timing and filter cards. This is the page's
                    // own key list, NOT animationConfigKeys, because the
                    // shader-tree key is per-event state that the scope above
                    // already handled.
                    const Settings::ConfigKeyList keys = animationPageConfigKeys(page);
                    if (!keys.isEmpty()) {
                        m_s.settings->resetKeys(keys);
                    }
                }
            } else {
                // WholeTree library leaf: both per-event trees plus every animation key.
                if (m_s.animations != nullptr && m_s.animations->clearAllOverrides() < 0) {
                    failed = true;
                } else {
                    m_s.settings->resetKeys(animationConfigKeys());
                }
            }
        }
        reconcilePagesDirty(pageGroupChildren().value(QStringLiteral("animations")));
        if (failed) {
            // Same contract as the Quick Shortcuts branch: a reset that changed
            // nothing is indistinguishable from a successful reset of an
            // already-default page, so it must say so. Without this the user
            // presses Reset, the page stays dirty, and the only trace is a
            // qCWarning inside AnimationsPageController.
            Q_EMIT pageResetFailed(page, QString(ReasonOverridesNotCleared));
        }
        return;
    }

    // Decoration pages: reset to the built-in defaults. The stored blob holds
    // only user edits; the built-in card chrome for the OSD and popups is a
    // read-side seed layer (Settings::decorationProfileTree overlays
    // ConfigDefaults::decorationProfileTree at lowest precedence). So a SURFACE
    // page clears only its own root subtree's overrides. The seeds show
    // through again, restoring the default chrome for seeded surfaces and "no
    // decoration" everywhere else, and the other four roots (and the
    // global baseline) stay standing. A non-surface leaf (sets/shaders, empty root)
    // resets the whole tree key.
    // Staged like ordinary edits: Save commits, Discard restores the baseline.
    // Same NOTIFY-storm suppression as the manifest path.
    if (isDecorationPage(page)) {
        {
            const ScopedFlag loadingScope(m_loading);
            const QString root = decorationSurfaceRoot(page);
            if (root.isEmpty()) {
                m_s.settings->resetKeys(decorationConfigKeys());
            } else {
                // Only this root's overrides go; the stored default for a surface
                // subtree is "no user overrides", and the write path strips
                // whatever seed-injected entries the merged read view carried, so
                // the seeds re-surface on the next read.
                PhosphorSurfaceShaders::DecorationProfileTree tree = m_s.settings->decorationProfileTree();
                if (clearOverridesInScope(tree, [&root](const QString& path) {
                        return decorationPathInRoot(path, root);
                    })) {
                    m_s.settings->setDecorationProfileTree(tree);
                }
            }
        }
        // isPageDirty(decoration) is value-based. Reconcile EVERY decoration
        // leaf, not just the active page: a subtree reset can flip a sibling
        // parent/child leaf's badge, and any stale m_dirtyPages entry left by an
        // edit made while another leaf was active must clear too or needsSave()
        // sticks true with no badge to explain it (mirrors the discardPage
        // decoration branch). Batched so dirtyPagesChanged fires at most once.
        reconcilePagesDirty(pageGroupChildren().value(QStringLiteral("decorations")));
        return;
    }

    // Parent category (e.g. "snapping" / "tiling"): reset every resettable leaf
    // beneath it, mirroring discardPage's parent-category branch. Reset is
    // invoked with activeDirtyScope, which in advanced mode equals activePage (a
    // leaf, handled above) but in simple mode hoists a condensed page to its
    // group, so "snapping" / "tiling" / "animations" arrive here and must reset
    // the hidden advanced siblings the rail badge aggregates, or Reset visibly
    // no-ops against a still-badged group. Condensed simple children are skipped:
    // they own no keys and would only re-reset their backing pages, always
    // siblings already in this same set (the guard discardPage uses too). A child
    // that is itself a group is skipped for the same release-build reason the
    // backing-page branch skips a backing key: pageGroupChildren() values are leaf
    // ids only today, but a future nested group would otherwise recurse forever.
    const auto& groups = pageGroupChildren();
    const auto git = groups.constFind(page);
    if (git != groups.constEnd()) {
        const PageRegistry::BatchScope batch(*m_s.pages);
        for (const QString& child : *git) {
            if (pageSupportsReset(child) && !simplePageBackingPages().contains(child) && !groups.contains(child))
                resetPage(child);
        }
        return;
    }

    // Anything reaching here matched no manifest entry, no backing-page
    // delegation, no ordering / shortcut / virtual-screen / shared-domain
    // branch, and no child group, so there is nothing to reset.
    qCWarning(PhosphorPlacementSettings::lcCore) << "resetPage: no config manifest or child group for page" << page;
}

void SettingsSession::refuseReset(const QString& page)
{
    qCWarning(PhosphorPlacementSettings::lcCore) << "resetPage: the page" << page << "cannot be reset";
    Q_EMIT pageResetFailed(page, QString(ReasonResetUnsupported));
}

void SettingsSession::discardPage(const QString& page)
{
    const auto& manifest = pageOwnedConfigKeys();
    const auto it = manifest.constFind(page);
    if (it != manifest.constEnd()) {
        {
            const ScopedFlag loadingScope(m_loading);
            m_s.settings->discardKeys(*it);
        }
        // Every owned key is back at the committed baseline, so the page is clean.
        reconcilePageDirty(page);
        return;
    }

    // Condensed SimpleOnly pages own no keys. Discard delegates to each
    // backing advanced page (mirrors resetPage; reconcilePageDirty cascades
    // back to this page).
    {
        const auto& backing = simplePageBackingPages();
        const auto backingIt = backing.constFind(page);
        if (backingIt != backing.constEnd()) {
            const PageRegistry::BatchScope batch(*m_s.pages);
            for (const QString& backingPage : *backingIt) {
                // Same acyclic guard as resetPage's delegation above.
                if (backing.contains(backingPage))
                    continue;
                discardPage(backingPage);
            }
            return;
        }
    }

    // Ordering pages: drop the staged custom order so the effective order falls
    // back to the saved value.
    if (PlacementOrder* order = placementOrderFor(page)) {
        order->discard();
        reconcilePageDirty(page);
        return;
    }

    // Quick Shortcuts: drop the mode's staged quick-slot edits so the getters
    // fall back to the daemon's saved slots.
    if (isShortcutsPage(page)) {
        const int wireMode = quickSlotModeForPage(page);
        if (m_s.staging->hasStagedQuickSlots(wireMode)) {
            m_s.staging->clearQuickSlots(wireMode);
            Q_EMIT quickLayoutSlotsChanged();
        }
        reconcilePageDirty(page);
        return;
    }

    // Virtual Screens: drop every staged virtual-screen edit so the editor
    // falls back to the daemon's saved configs. The Discard menu item is only
    // enabled while staged edits exist, so there is always something to clear.
    if (page == QLatin1String("virtualscreens")) {
        m_s.virtualScreens->clear();
        m_s.pages->syncDirtyMembership(page, false);
        // Always emit so the page's dirtyPagesChanged handler re-reads the
        // reverted config, even if other pages keep the global flag dirty.
        m_s.pages->announceDirtyPages();
        return;
    }

    // Animation pages: discard reverts to the committed baseline, scoped like the
    // decoration domain below. A SURFACE leaf reverts only its own event
    // subtree: its timing-tree entries (revertPendingUnder) and its
    // shader-tree paths (restored to baseline). It also reverts only the
    // config keys it owns (animationPageConfigKeys), so a discard on OSDs
    // cannot drop a pending Windows edit. General reverts only its config
    // keys. A library leaf reverts the whole tree via
    // discardKeys(animationConfigKeys()), which carries BOTH profile trees;
    // revertPending alongside it only drops the page's memo.
    // Reverting the shader tree re-emits shaderProfileTreeChanged, which the
    // controller observes to refresh the cards.
    if (isAnimationPage(page)) {
        const AnimationPageScope scope = animationPageScope(page);
        // ONE scope over the whole chain, matching resetPage. Every branch
        // needs it for the same reason (the revert provokes settings NOTIFYs,
        // and without suppression they reach onSettingsPropertyChanged and
        // re-dirty the active page in the middle of the discard that is
        // clearing it), and the two functions are written to be diffed against
        // each other. Three separate scopes made a reader prove the forms
        // equivalent instead of see it.
        //
        // The explicit block is load-bearing: the scope MUST close before the
        // reconcile below, which reads the dirty state the discard just
        // produced. Letting it run to the end of the `if` would leave
        // suppression up across the reconcile.
        // Set when a revert refuses, which since schema v8 means exactly one
        // thing: no settings object to read a baseline from, i.e. a wiring bug.
        // Mirrors resetPage's `failed`/pageResetFailed pairing so a refused
        // Discard is not silent (the value-based reconcile leaves the page
        // badged, and without a word the user reads that as "Discard did
        // nothing"), and gates the remaining steps so a refusal cannot leave
        // the event half-reverted.
        bool failed = false;
        {
            const ScopedFlag loadingScope(m_loading);
            if (scope.kind == AnimationPageScope::ConfigOnly) {
                m_s.settings->discardKeys(animationPageConfigKeys(page));
            } else if (scope.kind == AnimationPageScope::EventSubtree) {
                if (m_s.animations != nullptr
                    && !m_s.animations->revertPendingUnder(
                        animationScopedTimingPaths(scope, m_s.animations->storedTimingPaths()))) {
                    failed = true;
                }
                // Gated on the timing half having landed, the same way
                // resetPage gates its own second and third steps. Without the
                // gate a refused timing revert still reverted the pack half and
                // the general keys, leaving the event split down the middle:
                // the pack back at its baseline, the timing still staged. The
                // page reports the failure either way, but a partial revert is
                // a worse thing to report than a refused one.
                if (!failed) {
                    // Shader tree: restore only this scope's paths to their baseline value
                    // (re-add / change / remove), leaving the other surfaces' staged
                    // edits. Covered by the scope opened above.
                    PhosphorAnimationShaders::ShaderProfileTree current = m_s.settings->shaderProfileTree();
                    const PhosphorAnimationShaders::ShaderProfileTree baseline =
                        m_s.settings->committedShaderProfileTree();
                    if (restoreScopeToBaseline(current, baseline, [&scope](const QString& path) {
                            return animationPathInScope(path, scope);
                        })) {
                        m_s.settings->setShaderProfileTree(current);
                    }
                    // A page that owns config keys discards them too (the simple
                    // page and Windows), mirroring its reset scope.
                    const Settings::ConfigKeyList keys = animationPageConfigKeys(page);
                    if (!keys.isEmpty())
                        m_s.settings->discardKeys(keys);
                }
            } else {
                // WholeTree library leaf. Same gate as the subtree branch and
                // as resetPage: a refused revert must not leave half the leaf
                // reverted.
                if (m_s.animations != nullptr && !m_s.animations->revertPending()) {
                    failed = true;
                }
                if (!failed) {
                    m_s.settings->discardKeys(animationConfigKeys());
                }
            }
        }

        // Reconcile every animation leaf against the value-based truth (this
        // surface clean post-discard; siblings unchanged). Value-based on purpose:
        // revertPendingUnder can refuse mid-async or retain a failed restore.
        // Batched: one emission at most.
        reconcilePagesDirty(pageGroupChildren().value(QStringLiteral("animations")));
        if (failed) {
            Q_EMIT pageDiscardFailed(page, QString(ReasonOverridesNotCleared));
        }
        return;
    }

    // Decoration pages: discard reverts to the committed baseline. A SURFACE page
    // reverts only its own root subtree. Each such path is restored to the
    // baseline's value (re-added, changed, or removed) while the other four
    // roots' staged edits stand, so discarding OSDs cannot drop a pending
    // Windows edit.
    // A non-surface leaf (sets/shaders, empty root) reverts the whole tree key via
    // discardKeys. Either way the setDecorationProfileTree / discardKeys write
    // re-emits decorationProfileTreeChanged, which DecorationPageController
    // forwards as profilesChanged so the open cards refresh.
    if (isDecorationPage(page)) {
        {
            const ScopedFlag loadingScope(m_loading);
            const QString root = decorationSurfaceRoot(page);
            if (root.isEmpty()) {
                m_s.settings->discardKeys(decorationConfigKeys());
            } else {
                PhosphorSurfaceShaders::DecorationProfileTree current = m_s.settings->decorationProfileTree();
                const PhosphorSurfaceShaders::DecorationProfileTree baseline =
                    m_s.settings->committedDecorationProfileTree();
                if (restoreScopeToBaseline(current, baseline, [&root](const QString& path) {
                        return decorationPathInRoot(path, root);
                    })) {
                    m_s.settings->setDecorationProfileTree(current);
                }
            }
        }
        // Reconcile every decoration leaf against the value-based truth (this
        // surface clean post-discard; siblings unchanged). Batched: one emission
        // at most.
        reconcilePagesDirty(pageGroupChildren().value(QStringLiteral("decorations")));
        return;
    }

    // Parent category (e.g. "snapping" / "tiling" / "placement"): discard every
    // discardable leaf beneath it. Lets the sidebar's section-disable confirm
    // drop a whole mode's staged edits before flipping the enable flag, rather
    // than relying on the framework PageAdapter::discard() no-op.
    const auto& groups = pageGroupChildren();
    const auto git = groups.constFind(page);
    if (git == groups.constEnd()) {
        qCWarning(PhosphorPlacementSettings::lcCore)
            << "discardPage: no config manifest or child group for page" << page;
        return;
    }
    // Dispatch on pageSupportsDiscard, not manifest membership: the ordering and
    // per-mode Quick Shortcuts children are deliberately absent from the config manifest
    // (they revert through their own staged machinery) yet isPageDirty recurses
    // into them, so a parent is reported dirty when only they are edited. A
    // manifest-only walk would leave those staged edits in place, and the
    // section-disable confirm would then apply a partial edit. That is exactly what that
    // confirm exists to prevent. Non-discardable children (e.g. shaders browser)
    // return false and are skipped, as are the condensed simple pages. They
    // own no keys and would only re-discard their backing pages, which are
    // always siblings in this same set. A child that is itself a group is
    // skipped for the same release-build reason the backing-page branch skips a
    // backing key: values are leaf ids today, but a future nested group would
    // otherwise recurse forever.
    const PageRegistry::BatchScope batch(*m_s.pages);
    for (const QString& child : *git) {
        if (pageSupportsDiscard(child) && !simplePageBackingPages().contains(child) && !groups.contains(child))
            discardPage(child);
    }
}

} // namespace PhosphorPlacementSettings
