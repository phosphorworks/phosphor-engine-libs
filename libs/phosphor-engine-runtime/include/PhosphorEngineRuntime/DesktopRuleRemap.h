// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorRules/Rule.h>

#include <QList>
#include <QString>

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>

namespace PhosphorEngineRuntime {

/// Returns the desktop that @p rule names when the rule is one context's own
/// setting: its assignment, a disable switch, or another rule of the exact
/// context shape that carries only context actions. The result is 1-based,
/// 0 for every desktop, or -1 for any other rule (a window rule).
/// The test is ContextRuleBridge::contextSettingDims, which remapContextRules
/// applies to pick the rules that it moves with their desktop and drops with a
/// removed one.
inline int contextSettingDesktop(const PhosphorRules::Rule& rule)
{
    QString screenId;
    int desktop = 0;
    QString activity;
    return PhosphorEngineRules::ContextRuleBridge::contextSettingDims(rule, screenId, desktop, activity) ? desktop : -1;
}

/// Whether @p rule is one context's own setting (contextSettingDesktop).
inline bool isContextSettingRule(const PhosphorRules::Rule& rule)
{
    return contextSettingDesktop(rule) >= 0;
}

/// Whether a context setting in @p rules names desktop @p desktop (1-based),
/// on any screen and in any activity. Such a setting is lost when that
/// desktop is removed and another desktop takes its number, so the dynamic
/// workspaces keep the desktop (WorkspaceReconciler::setKeepDesktopPredicate).
/// False for a desktop number below 1.
inline bool contextSettingsNameDesktop(const QList<PhosphorRules::Rule>& rules, int desktop)
{
    return desktop >= 1 && std::any_of(rules.cbegin(), rules.cend(), [desktop](const PhosphorRules::Rule& rule) {
               return contextSettingDesktop(rule) == desktop;
           });
}

/// @p applies narrowed to the context settings while @p workspacesLive (dynamic
/// workspaces run). A desktop renumber then holds the window rules as written:
/// not renumbered and not switched off for a removed desktop. A context's own
/// settings still move with their desktop. The daemon applies this filter to
/// its saved rules, and the settings app applies it to its unsaved rules, so
/// both end on the same rules.
inline std::function<bool(const PhosphorRules::Rule&)>
holdWindowRulesWhile(bool workspacesLive, std::function<bool(const PhosphorRules::Rule&)> applies)
{
    if (!workspacesLive) {
        return applies;
    }
    if (!applies) {
        return isContextSettingRule;
    }
    return [applies = std::move(applies)](const PhosphorRules::Rule& rule) {
        return isContextSettingRule(rule) && applies(rule);
    };
}

/// @p rules after KWin's desktop list changed by @p remap, or std::nullopt when
/// no rule changed. The rules of a desktop that moved move with it. The rules
/// of a desktop that is absent after the change keep its number, so they apply
/// again when a desktop has that number (DesktopRemap::settingTarget). Only a
/// removed desktop whose number another desktop holds now loses its context
/// settings, and its window rules are switched off. @p applies picks the rules
/// that the change reaches, as ContextRuleBridge::ContextRemap::applies does.
inline std::optional<QList<PhosphorRules::Rule>>
renumberDesktopRules(const QList<PhosphorRules::Rule>& rules, const PhosphorEngine::DesktopRemap& remap,
                     std::function<bool(const PhosphorRules::Rule&)> applies = {})
{
    return PhosphorEngineRules::ContextRuleBridge::remapContextRules(rules,
                                                                     {[&remap](int desktop) {
                                                                          return remap.settingTarget(desktop);
                                                                      },
                                                                      {},
                                                                      std::move(applies)});
}

} // namespace PhosphorEngineRuntime
