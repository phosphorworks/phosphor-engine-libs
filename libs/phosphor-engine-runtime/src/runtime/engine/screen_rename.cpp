// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The id flip of an output that stays connected. A monitor of the same
// model that connects or leaves flips the id of the other output between its
// bare and its connector-qualified spelling
// (ScreenManager::screenIdentifierChanged). Every store keyed on the screen id
// moves with it here, ahead of the start.cpp handler's desktop seed. The window tracking
// service (snap state, placement records) and the workspace controller
// (own-workspace records) follow the flip through their own handlers.

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/ScreenRenameHold.h>
#include <PhosphorEngineRuntime/ScreenRuleRename.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngine/OwnWorkspaceHoldLookup.h>
#include <PhosphorEngine/ScreenRename.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorZones/LayoutRegistry.h>
#include "runtime/engine/screen_rename_p.h"

#include <QHash>

namespace PhosphorEngineRuntime {

void ScreenRenameAccess::renameScreenEverywhere(EngineRuntime& runtime, const QString& oldId, const QString& newId)
{
    using PhosphorEngine::renameScreenKeys;
    if (oldId.isEmpty() || newId.isEmpty() || oldId == newId) {
        return;
    }
    // The order matters. The screen manager already lists the new id, and a
    // settings change runs updateEngineScreens at once. So the engines and
    // this runtime's per-screen memos move first, then the rules and the
    // per-screen settings. The caller holds the settings signals until the
    // per-output desktop has moved as well (ScreenRenameHold::begin).
    //
    // The engines first: the tiling and scrolling states of every desktop and
    // activity of the output. The snap engine's state moved already, through the
    // window tracking service, which hears of the flip first.
    if (auto* autotile = qobject_cast<PhosphorTileEngine::AutotileEngine*>(runtime.m_autotileEngine.get())) {
        PhosphorTileEngine::renameScreen(*autotile, oldId, newId);
    }
    if (auto* scroll = qobject_cast<PhosphorScrollEngine::ScrollEngine*>(runtime.m_scrollEngine.get())) {
        PhosphorScrollEngine::renameScreen(*scroll, oldId, newId);
    }
    // The orders saved for a return to tiling or scrolling, the screen sets
    // of the last updateEngineScreens and the memos of what was last resolved
    // per screen.
    renameScreenKeys(runtime.m_lastEngineOrders, oldId, newId);
    renameScreenKeys(runtime.m_transitionFocusSeed, oldId, newId);
    renameScreenKeys(runtime.m_derivedAutotileScreens, oldId, newId);
    renameScreenKeys(runtime.m_derivedScrollingScreens, oldId, newId);
    renameScreenKeys(runtime.m_scrollFfmMaxScrollPercent, oldId, newId);
    renameScreenKeys(runtime.m_lastTiledCountByScreen, oldId, newId);
    renameScreenKeys(runtime.m_lastAnnouncedTemplateByScreen, oldId, newId);
    // The active layout of each screen. Left under the old id, the reconcile
    // that the rule write below schedules would see a layout change on the
    // output (resnap and OSD) where there is none. The bus mirror gets the
    // same keys: the new ids gain their layout, and the old ids lose it.
    QSet<QString> movedAssignments;
    for (auto it = runtime.m_activeAssignmentByScreen.constBegin(); it != runtime.m_activeAssignmentByScreen.constEnd();
         ++it) {
        const QString to = PhosphorEngine::screenIdAfterRename(it.key(), oldId, newId);
        if (!to.isEmpty()) {
            movedAssignments.insert(it.key());
            movedAssignments.insert(to);
        }
    }
    if (renameScreenKeys(runtime.m_activeAssignmentByScreen, oldId, newId) > 0 && runtime.m_layoutService) {
        QHash<QString, QString> activeIds;
        activeIds.reserve(runtime.m_activeAssignmentByScreen.size());
        for (auto it = runtime.m_activeAssignmentByScreen.constBegin();
             it != runtime.m_activeAssignmentByScreen.constEnd(); ++it) {
            activeIds.insert(it.key(), it.value().assignmentId);
        }
        runtime.m_layoutService->publishActiveAssignments(activeIds, movedAssignments);
    }
    // The configuration: the modes, layouts, algorithms, templates, gaps and
    // disable switches of the output are rules. The layout registry writes
    // them as its own write, so that the session layout switches of the
    // output move with them, and moves the layouts' allowed screens.
    if (runtime.m_layoutManager) {
        std::optional<QList<PhosphorRules::Rule>> rules;
        if (runtime.m_ruleStore) {
            rules = renameScreenRules(runtime.m_ruleStore->ruleSet().rules(), oldId, newId);
        }
        PhosphorZones::renameScreen(*runtime.m_layoutManager, oldId, newId, rules);
    }
    // The per-screen overrides.
    if (runtime.m_settings) {
        ScreenRenameHold::renamePerScreenSettings(*runtime.m_settings, oldId, newId);
    }
    qCInfo(lcDaemon) << "Screen" << oldId << "renamed" << newId << "with its rules, settings and engine state";
}

namespace {

// Only the thread of the runtime reaches it, as for every member of the
// runtime.
struct Owed
{
    int count = 0;
    // Drops the entry when its runtime goes while a release is still owed.
    QMetaObject::Connection destroyed;
};

QHash<const EngineRuntime*, Owed>& owedReleases()
{
    static QHash<const EngineRuntime*, Owed> instance;
    return instance;
}

} // namespace

void ScreenRenameAccess::oweRelease(EngineRuntime& runtime)
{
    Owed& owed = owedReleases()[&runtime];
    if (owed.count++ == 0) {
        const EngineRuntime* const key = &runtime;
        owed.destroyed = QObject::connect(&runtime, &QObject::destroyed, [key]() {
            owedReleases().remove(key);
        });
    }
}

bool ScreenRenameAccess::takeRelease(const EngineRuntime& runtime)
{
    const auto it = owedReleases().find(&runtime);
    if (it == owedReleases().end()) {
        return false;
    }
    if (--it->count == 0) {
        QObject::disconnect(it->destroyed);
        owedReleases().erase(it);
    }
    return true;
}

} // namespace PhosphorEngineRuntime
