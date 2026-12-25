// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The identifier flip of an output that stays connected. A monitor of the same
// model that connects or leaves flips the id of the other output between its
// bare and its connector-qualified spelling
// (ScreenManager::screenIdentifierChanged). Every store keyed on the screen id
// moves with it here, ahead of the start.cpp handler's desktop seed. The window tracking
// service (snap state, placement records) and the workspace controller
// (own-workspace records) follow the flip through their own handlers.

#include "outsiderules.h"

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/ScreenRuleRename.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorEngine/OwnWorkspaceHoldLookup.h>
#include <PhosphorEngine/ScreenRename.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorZones/LayoutRegistry.h>

namespace PhosphorEngineRuntime {

void EngineRuntime::renameScreenEverywhere(const QString& oldId, const QString& newId)
{
    using PhosphorEngine::renameScreenKeys;
    if (oldId.isEmpty() || newId.isEmpty() || oldId == newId) {
        return;
    }
    // The order matters. The screen manager already lists the new id, and a
    // settings change runs updateEngineScreens at once. So the engines and
    // this runtime's per-screen memos move first, then the rules and the
    // per-screen settings. The caller holds the settings signals until the
    // per-output desktop has moved as well (Settings::beginScreenRename).
    //
    // The engines first: the tiling and scrolling states of every desktop and
    // activity of the output. The snap engine's state moved already, through the
    // window tracking service, which hears of the flip first.
    if (auto* autotile = qobject_cast<PhosphorTileEngine::AutotileEngine*>(m_autotileEngine.get())) {
        autotile->renameScreen(oldId, newId);
    }
    if (auto* scroll = qobject_cast<PhosphorScrollEngine::ScrollEngine*>(m_scrollEngine.get())) {
        scroll->renameScreen(oldId, newId);
    }
    if (m_windowTracker) {
        m_windowTracker->renameSuspendedPlaces(oldId, newId);
    }
    // The orders saved for a return to tiling or scrolling, the screen sets
    // of the last updateEngineScreens and the memos of what was last resolved
    // per screen.
    renameScreenKeys(m_lastEngineOrders, oldId, newId);
    renameScreenKeys(m_transitionFocusSeed, oldId, newId);
    renameScreenKeys(m_derivedAutotileScreens, oldId, newId);
    renameScreenKeys(m_derivedScrollingScreens, oldId, newId);
    renameScreenKeys(m_scrollFfmMaxScrollPercent, oldId, newId);
    renameScreenKeys(m_lastTiledCountByScreen, oldId, newId);
    renameScreenKeys(m_lastAnnouncedTemplateByScreen, oldId, newId);
    m_reshapeTracker.renameRecords(oldId, newId);
    // The active layout of each screen. Left under the old id, the reconcile
    // that the rule write below schedules would see a layout change on the
    // output (resnap and OSD) where there is none. The bus mirror gets the
    // same keys: the new ids gain their layout, and the old ids lose it.
    QSet<QString> movedAssignments;
    for (auto it = m_activeAssignmentByScreen.constBegin(); it != m_activeAssignmentByScreen.constEnd(); ++it) {
        const QString to = PhosphorEngine::screenIdAfterRename(it.key(), oldId, newId);
        if (!to.isEmpty()) {
            movedAssignments.insert(it.key());
            movedAssignments.insert(to);
        }
    }
    if (renameScreenKeys(m_activeAssignmentByScreen, oldId, newId) > 0 && m_layoutService) {
        QHash<QString, QString> activeIds;
        activeIds.reserve(m_activeAssignmentByScreen.size());
        for (auto it = m_activeAssignmentByScreen.constBegin(); it != m_activeAssignmentByScreen.constEnd(); ++it) {
            activeIds.insert(it.key(), it.value().assignmentId);
        }
        m_layoutService->publishActiveAssignments(activeIds, movedAssignments);
    }
    // The configuration: the modes, layouts, algorithms, templates, gaps and
    // disable switches of the output are rules. The layout registry writes
    // them as its own write, so that the session layout switches of the
    // output move with them, and moves the layouts' allowed screens.
    if (m_layoutManager) {
        const auto rename = [&oldId, &newId](const QList<PhosphorRules::Rule>& rules) {
            return renameScreenRules(rules, oldId, newId);
        };
        const OutsideRules outside(m_ruleStore.get());
        std::optional<QList<PhosphorRules::Rule>> rules;
        if (m_ruleStore) {
            rules = rename(m_ruleStore->ruleSet().rules());
        }
        m_layoutManager->renameScreen(oldId, newId, rules);
        outside.move(rename);
    }
    // The per-screen overrides.
    if (m_settings) {
        m_settings->renamePerScreenSettings(oldId, newId);
    }
    qCInfo(lcDaemon) << "Screen" << oldId << "renamed" << newId << "with its rules, settings and engine state";
}

} // namespace PhosphorEngineRuntime
