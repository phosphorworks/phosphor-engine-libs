// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/WorkspaceRuleKeep.h>

#include <PhosphorEngineRuntime/DesktopRuleRemap.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorWorkspaces/WorkspaceReconciler.h>

#include <QObject>
#include <QSet>

#include <algorithm>
#include <memory>
#include <utility>

namespace PhosphorEngineRuntime {

namespace {

/// The desktop numbers that a context setting in @p store names.
QSet<int> keptDesktopNumbers(const PhosphorRules::RuleStore& store)
{
    QSet<int> kept;
    const QList<PhosphorRules::Rule> rules = store.ruleSet().rules();
    for (const PhosphorRules::Rule& rule : rules) {
        const int desktop = contextSettingDesktop(rule);
        if (desktop >= 1) {
            kept.insert(desktop);
        }
    }
    return kept;
}

QList<int> sorted(const QSet<int>& numbers)
{
    QList<int> list(numbers.cbegin(), numbers.cend());
    std::sort(list.begin(), list.end());
    return list;
}

} // namespace

void keepDesktopsThatRulesName(PhosphorWorkspaces::WorkspaceReconciler& reconciler, PhosphorRules::RuleStore& store,
                               std::function<QStringList()> desktopIds, QObject* context)
{
    // The numbers are read once for each change of the rules, not for each
    // desktop that the reaper checks.
    auto kept = std::make_shared<QSet<int>>(keptDesktopNumbers(store));
    if (!kept->isEmpty()) {
        qCInfo(lcDaemon) << "dynamic workspaces keep the desktops that context settings name:" << sorted(*kept);
    }
    reconciler.setKeepDesktopPredicate([kept, desktopIds = std::move(desktopIds)](const QString& desktopId) {
        const int desktop = static_cast<int>(desktopIds().indexOf(desktopId)) + 1;
        return desktop >= 1 && kept->contains(desktop);
    });
    QObject::connect(&store, &PhosphorRules::RuleStore::rulesChanged, context, [&reconciler, &store, kept]() {
        QSet<int> now = keptDesktopNumbers(store);
        if (now == *kept) {
            return;
        }
        qCInfo(lcDaemon) << "dynamic workspaces keep the desktops that context settings name:" << sorted(now);
        *kept = std::move(now);
        reconciler.onKeptDesktopsChanged();
    });
}

} // namespace PhosphorEngineRuntime
