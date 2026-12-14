// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengineruntime_export.h"

#include <QStringList>

#include <functional>

class QObject;

namespace PhosphorRules {
class RuleStore;
}
namespace PhosphorWorkspaces {
class WorkspaceReconciler;
}

namespace PhosphorEngineRuntime {

/// Makes the reaper of @p reconciler keep each empty desktop that a context
/// setting in @p store names (contextSettingsNameDesktop). The settings are
/// keyed by desktop number. Reaping such a desktop gives its number to the
/// next desktop, and the renumber drops them (renumberDesktopRules). An
/// automatic reap must not delete the user's configuration.
///
/// @p desktopIds answers KWin's desktop ids in position order. A desktop id
/// that the list does not hold is not kept, and the destroy check asks again
/// against the list when its debounce fires. The kept desktop numbers are
/// read again on each change of the rules, and a change of the kept numbers
/// makes the reaper check the desktops again (WorkspaceReconciler::onKeptDesktopsChanged).
/// @p context owns the connection that does this.
///
/// Lifetimes: the predicate borrows @p store and calls @p desktopIds, and the
/// connection calls @p reconciler. Clear the predicate
/// (WorkspaceReconciler::setKeepDesktopPredicate with an empty function) and
/// delete @p context before the store, the source of @p desktopIds or the
/// reconciler goes away.
PHOSPHORENGINERUNTIME_EXPORT void keepDesktopsThatRulesName(PhosphorWorkspaces::WorkspaceReconciler& reconciler,
                                                            PhosphorRules::RuleStore& store,
                                                            std::function<QStringList()> desktopIds, QObject* context);

} // namespace PhosphorEngineRuntime
