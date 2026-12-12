// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorIdentity/WindowId.h>

#include <QString>

namespace PhosphorEngine {

/// Finds the own-workspace hold of a window in @p holds, a map from the full
/// window id to the hold of an engine.
///
/// An engine keys its holds on the full id, and canonicalizes the id that it
/// is given through the window registry. The workspace controller names a
/// window by its bare instance id. The registry does not know a window that
/// closed while the daemon was down, so the canonical id of such a window is
/// the bare id, and an exact lookup misses its restored hold. A miss
/// therefore compares the instance id of each key. Unlike
/// PhosphorIdentity::WindowId::sameWindowInstance, which matches a bare id
/// only exactly, this lookup finds a full id from its bare instance id.
template<typename Holds>
auto findOwnWorkspaceHold(Holds& holds, const QString& windowId) -> decltype(holds.find(windowId))
{
    auto it = holds.find(windowId);
    if (it != holds.end()) {
        return it;
    }
    const QString instanceId = PhosphorIdentity::WindowId::extractInstanceId(windowId);
    if (instanceId.isEmpty()) {
        return holds.end();
    }
    for (it = holds.begin(); it != holds.end(); ++it) {
        if (PhosphorIdentity::WindowId::extractInstanceId(it.key()) == instanceId) {
            return it;
        }
    }
    return holds.end();
}

} // namespace PhosphorEngine
