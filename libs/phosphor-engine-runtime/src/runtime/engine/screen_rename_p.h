// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QString>

namespace PhosphorEngineRuntime {

class EngineRuntime;

/// The screen rename of EngineRuntime (screen_rename.cpp). A friend type and
/// state kept outside the runtime, not members, so that EngineRuntime keeps
/// its ABI on this release branch.
class ScreenRenameAccess
{
public:
    ScreenRenameAccess() = delete;

    /// Moves everything keyed on @p oldId to @p newId when the id of a
    /// connected output flips (ScreenManager::screenIdentifierChanged). The
    /// tiling and scrolling engines' state moves first, then the runtime's
    /// per-screen memos, the rules, the session layout switches and the
    /// layouts' allowed screens, and the per-screen settings last. Runs
    /// before the desktop manager's seed lays the output out under the new
    /// id.
    static void renameScreenEverywhere(EngineRuntime& runtime, const QString& oldId, const QString& newId);

    /// One more rename whose held settings signals the workspace wiring
    /// releases after the controller has re-keyed (initializeWorkspaces).
    /// The entry goes when the runtime is destroyed.
    static void oweRelease(EngineRuntime& runtime);
    /// Takes one owed release. False when none is owed. teardownWorkspaces
    /// takes what is still owed when it drops the wiring.
    static bool takeRelease(const EngineRuntime& runtime);
};

} // namespace PhosphorEngineRuntime
