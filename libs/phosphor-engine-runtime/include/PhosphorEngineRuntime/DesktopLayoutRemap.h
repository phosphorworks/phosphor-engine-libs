// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QHash>
#include <QList>
#include <QUuid>

#include <functional>
#include <optional>
#include <utility>

namespace PhosphorEngineRuntime {

/// Writes @p renumberedRules, the rules after KWin's desktop list changed by
/// @p remap, and moves the session layout switches of @p registry with their
/// desktops in the same step (LayoutRegistry::renumberDesktops). The registry
/// writes the rules as its own write, so the moved assignment rules do not
/// drop the moved session switches. A session switch of a removed desktop
/// goes. With @p moveSessionLayer false the session layer stays as it is:
/// the late start-up renumber moves only what was restored from disk, and a
/// session switch is always made in the live numbering. Without a registry
/// the rules go to @p store directly.
inline void renumberRulesAndSessionLayer(PhosphorRules::RuleStore* store, PhosphorZones::LayoutRegistry* registry,
                                         const PhosphorEngine::DesktopRemap& remap,
                                         const std::optional<QList<PhosphorRules::Rule>>& renumberedRules,
                                         bool moveSessionLayer)
{
    if (registry) {
        std::function<int(int)> position;
        if (moveSessionLayer && !remap.isIdentity()) {
            position = [remap](int desktop) {
                return remap.map(desktop);
            };
        }
        registry->renumberDesktops(position, renumberedRules);
        return;
    }
    if (store && renumberedRules) {
        store->setAllRules(*renumberedRules);
    }
}

/// Moves the desktops that each layout of @p registry is allowed on after
/// KWin's desktop list changed by @p remap, as the context rules move: an
/// entry takes DesktopRemap::settingTarget, so the entry of a removed desktop
/// whose number is free keeps it, and the entry of a removed desktop whose
/// number another desktop holds now goes (renumberDesktopRules). @p applies
/// picks the layouts that the change reaches. Returns the number of changed
/// layouts.
inline int renumberLayoutAllowedDesktops(PhosphorZones::LayoutRegistry& registry,
                                         const PhosphorEngine::DesktopRemap& remap,
                                         const std::function<bool(const PhosphorZones::Layout&)>& applies = {})
{
    if (remap.isIdentity()) {
        return 0;
    }
    return registry.renumberAllowedDesktops(
        [&remap](int desktop) {
            return remap.settingTarget(desktop);
        },
        applies);
}

/// Whether a layout's allowed desktops are as @p startupAllowedDesktops
/// (by layout id) holds them, so not changed since start-up. The renumber
/// that a late first desktop list brings moves only those layouts, as it
/// moves only the rules that start-up found (F1045). A layout that start-up
/// did not record is not moved.
inline std::function<bool(const PhosphorZones::Layout&)>
unchangedStartupAllowedDesktops(QHash<QUuid, QList<int>> startupAllowedDesktops)
{
    return [startup = std::move(startupAllowedDesktops)](const PhosphorZones::Layout& layout) {
        const auto it = startup.constFind(layout.id());
        return it != startup.constEnd() && *it == layout.allowedDesktops();
    };
}

} // namespace PhosphorEngineRuntime
