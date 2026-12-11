// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/Settings.h>

#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>

namespace PhosphorPlacementSettings {

/// The ids of the navigable leaf pages. Keep it in sync with the `regPage`
/// and `regVirtual` registrations in buildApplicationController.
const QSet<QString>& validPageNames();

/// Condensed SimpleOnly page id → the advanced pages whose config keys it
/// surfaces. These pages own no keys of their own, so their dirty state,
/// Reset, and Discard all delegate to the backing pages, and a backing page's
/// reconcile cascades to them.
const QHash<QString, QStringList>& simplePageBackingPages();

/// Parent name → set of leaf child page names. Covers the top-level sidebar
/// categories AND the mid-level virtual parents nested beneath them (among
/// them snapping / tiling / scrolling under placement, and the animations-*
/// parents whose children don't share their prefix). See the definition for
/// the full classification rather than trusting a list here to stay current.
/// Drives dirty-state propagation in isPageDirty.
const QHash<QString, QSet<QString>>& pageGroupChildren();

/// The per-page config-key manifest: page id → the (group, key) pairs that
/// page owns. Scope is the config-store-backed settings pages; pages not
/// listed here revert through their own staged machinery rather than the
/// config manifest, not because they lack Reset/Discard. See the definition
/// for its hand-maintained partition and schema invariants.
const QHash<QString, Settings::ConfigKeyList>& pageOwnedConfigKeys();

/// The feature enable master switches behind a sidebar toggle (the three
/// placement modes and dynamic workspaces): manifest-owned for
/// dirty/save/discard but excluded from per-page Reset (a page Reset must not
/// switch its feature off or on).
const Settings::ConfigKeyList& resetExemptModeEnableKeys();

/// The default snapping layout and default scrolling template: manifest-owned
/// for dirty/save/discard but excluded from per-page Reset. They are SET from
/// the library pages' card context menus, so the owner page carries no editor
/// row for them and "reset this page" must not silently clear a selection the
/// page never shows.
const Settings::ConfigKeyList& resetExemptDefaultSelectionKeys();

} // namespace PhosphorPlacementSettings
