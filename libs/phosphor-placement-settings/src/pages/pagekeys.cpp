// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Page-class predicates and shared-domain config key lists used across the
// settings-app translation units. Each declaration in the header names its own
// consumers; they are not all the same pair.
//
// These lived in an anonymous namespace inside _pagestate.cpp until that file
// was split; internal linkage cannot span two translation units, so they are
// promoted here rather than duplicated. Same reason animationpagescope /
// decorationpagescope are their own pair: keeping one definition of "which
// pages are animation pages" is what stops the dirty check and the reset from
// ever disagreeing about a page's class.

#include "pages/pagekeys.h"
#include "placementsettingsnamespace.h"

#include "pages/pagetopology.h"
#include "pages/animationpagescope.h"
#include "pages/pagedata.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>

namespace PhosphorPlacementSettings {

// The drag-to-reorder pages. Their state is the staged order optional, not
// config-manifest keys, so per-page Reset/Discard dispatches to the ordering
// helpers rather than resetKeys/discardKeys.
OrderingPageKind orderingPageKind(const QString& page)
{
    if (page == QLatin1String("snapping-ordering")) {
        return OrderingPageKind::Snapping;
    }
    if (page == QLatin1String("tiling-ordering")) {
        return OrderingPageKind::Tiling;
    }
    if (page == QLatin1String("scrolling-ordering")) {
        return OrderingPageKind::Scrolling;
    }
    return OrderingPageKind::None;
}

// The three per-mode Quick Shortcuts pages (snapping, tiling, scrolling). Their
// editable state is the per-mode staged quick-slot layout assignments in
// StagingService (daemon-backed). The Workspaces Quick Shortcuts page is NOT
// one of them: its slot targets and chords are config keys, so it reverts
// through the page manifest like any other config page.
bool isShortcutsPage(const QString& page)
{
    return quickSlotModeForPage(page) != -1;
}

int quickSlotModeForPage(const QString& page)
{
    for (const int wireMode : {QuickSlotModeSnapping, QuickSlotModeTiling, QuickSlotModeScrolling}) {
        if (page == quickShortcutsPageId(wireMode)) {
            return wireMode;
        }
    }
    return -1;
}

QString quickShortcutsPageId(int wireMode)
{
    switch (wireMode) {
    case QuickSlotModeSnapping:
        return QStringLiteral("snapping-shortcuts");
    case QuickSlotModeTiling:
        return QStringLiteral("tiling-shortcuts");
    case QuickSlotModeScrolling:
        return QStringLiteral("scrolling-shortcuts");
    default:
        return QString();
    }
}

// The per-mode library pages. Their stores (layouts / algorithms / templates)
// write immediately rather than staging, so the pages are never dirty. See the
// header's note for how their set-as-default config write is attributed.
bool isLibraryPage(const QString& page)
{
    return page == QLatin1String("snapping-layouts") || page == QLatin1String("tiling-library")
        || page == QLatin1String("scrolling-templates");
}

bool isMarkOnlyPage(const QString& page)
{
    return page == QLatin1String("overview") || page == QLatin1String("rules") || page == QLatin1String("profiles")
        || page == QLatin1String("about") || page == QLatin1String("overlays-sets")
        || page == QLatin1String("overlays-shaders");
}

// Every animation leaf shares the single AnimationsPageController staging domain
// AND the single ShaderProfileTree key, but Reset/Discard/dirty are NOT
// whole-tree: each surface leaf owns one event-path subtree (see
// animationPageScope, which is the list. Do not maintain a second copy of it
// here), plus the condensed animations-simple page, which takes the same branch
// across several roots. The general leaf owns only the config keys, and the
// presets/sets/shaders library leaves act on the whole editable tree. Scoping keeps a Reset on one surface from
// wiping the others (mirrors the decoration domain below).
bool isAnimationPage(const QString& page)
{
    return pageGroupChildren().value(QStringLiteral("animations")).contains(page);
}

const QStringList& animationControllerPageIds()
{
    static const QStringList ids{
        QStringLiteral("animations-windows"),       QStringLiteral("animations-osds"),
        QStringLiteral("animations-overlays"),      QStringLiteral("animations-desktops"),
        QStringLiteral("animations-shell"),         QStringLiteral("animations-scrolling"),
        QStringLiteral("animations-window-motion"), QStringLiteral("animations-window-dragging"),
        QStringLiteral("animations-side-panels"),   QStringLiteral("animations-widgets"),
        QStringLiteral("animations-editor"),        QStringLiteral("animations-presets"),
    };
    return ids;
}

// The animation config keys OTHER than the per-event surfaces: the global
// enable, the baseline motion Profile blob, and window filtering. Owned by the
// Animations → General leaf. The ShaderProfileTree key is deliberately ABSENT,
// because it is per-event state scoped through animationPageScope, not a General-page
// key. The MotionProfileTree key is absent for exactly the same reason: since
// schema v8 it is a config key too, and it is per-event state scoped the same
// way. Both appear in animationConfigKeys() below, which is the whole-tree list.
const Settings::ConfigKeyList& animationGeneralConfigKeys()
{
    // The keys come from the page data of Animations > General.
    static const Settings::ConfigKeyList keys = PhosphorControl::configKeys(animationsGeneralPageEntries());
    return keys;
}

// The animation config keys of Animations > Windows, from its page data
// (none of its own now: a host row comes from an extension of the host).
const Settings::ConfigKeyList& animationWindowsConfigKeys()
{
    static const Settings::ConfigKeyList keys = PhosphorControl::configKeys(animationsWindowsPageEntries());
    return keys;
}

// The WHOLE animation "value" surface. It holds the keys of General and
// Windows PLUS BOTH profile trees. Only the non-surface library leaves
// (presets, motion sets and shaders) use it, because their Reset and Discard
// act on the entire editable tree.
//
// Both trees must be here. Since schema v8 per-event timing is a config key like
// everything else, and `revertPending()` no longer restores anything on its own
// (it drops the page's dirty memo and documents that the caller's
// `Settings::load()` does the actual revert). Leaving the motion key out meant
// Discard on those pages silently reverted the pack half and kept the timing
// half, reported no failure, and left the page badged with no way to clear it.
const Settings::ConfigKeyList& animationConfigKeys()
{
    using CD = ConfigDefaults;
    static const Settings::ConfigKeyList keys = []() {
        Settings::ConfigKeyList k = animationGeneralConfigKeys();
        k.append(animationWindowsConfigKeys());
        k.append({CD::animationsGroup(), CD::shaderProfileTreeKey()});
        k.append({CD::animationsGroup(), CD::motionProfileTreeKey()});
        return k;
    }();
    return keys;
}

// The config keys that the dirty mark, Reset and Discard of @p page act on,
// beside its event subtree. General and the simple page, which hosts the cards
// of General, own the General keys. Windows owns the keys of its page data.
// The library leaves own every key. The other event leaves own none.
Settings::ConfigKeyList animationPageConfigKeys(const QString& page)
{
    if (page == QLatin1String("animations-general") || page == QLatin1String("animations-simple"))
        return animationGeneralConfigKeys();
    if (page == QLatin1String("animations-windows"))
        return animationWindowsConfigKeys();
    if (animationPageScope(page).kind == AnimationPageScope::WholeTree)
        return animationConfigKeys();
    return {};
}

// AnimationPageScope / animationPageScope / animationPathUnderAny /
// animationPathInScope / animationScopedBuiltInPaths / shaderTreeScopeDiffers
// moved to animationpagescope.{h,cpp}: pure page→event-root scoping logic
// with no dependency on the composition root, split out for the same reason the
// decoration equivalents were (direct unit-testability without building the
// whole settings-app object graph).

// Every decoration leaf reads/writes the single shared DecorationProfileTree
// settings key (one JSON blob covering windows, OSDs, popups, shell surfaces
// and the pointer), so pageGroupChildren("decorations") (the canonical leaf
// set) identifies them all. Reset/Discard/dirty are NOT whole-tree, though:
// the five surface pages each own one root subtree (see decorationSurfaceRoot),
// so resetting OSDs must not touch the Windows overrides. Only the sets/shaders
// library leaves act on the whole editable tree.
bool isDecorationPage(const QString& page)
{
    return pageGroupChildren().value(QStringLiteral("decorations")).contains(page);
}

// decorationSurfaceRoot / decorationPathInRoot / decorationRootDiffers moved
// to decorationpagescope.{h,cpp}: they are pure page→root scoping logic with
// no dependency on the composition root, split out so the root dispatch and
// root-scoped diffing are directly unit-testable
// (tests/settings/test_decoration_page_scope.cpp) without constructing
// the whole settings-app object graph.

// The decoration "value" surface: one Store-backed key. It cannot ride the
// pageOwnedConfigKeys manifest (every decoration leaf would own the
// same key, violating the manifest's one-owner invariant), so the decoration
// branches in isPageDirty/resetPage/discardPage dispatch through this list
// instead. Unlike the animation domain there are no side files: reset/discard
// is entirely resetKeys/discardKeys, and the decorationProfileTreeChanged
// re-emit drives DecorationPageController::profilesChanged so open cards
// refresh.
//
// The Decorations.WindowFiltering knobs are NOT here. They live on the
// Decorations → General (window-appearance) page and ride that page's
// pageOwnedConfigKeys manifest entry, not this shared surface-tree domain.
const Settings::ConfigKeyList& decorationConfigKeys()
{
    using CD = ConfigDefaults;
    static const Settings::ConfigKeyList keys{
        {CD::decorationsGroup(), CD::decorationProfileTreeKey()},
    };
    return keys;
}
} // namespace PhosphorPlacementSettings
