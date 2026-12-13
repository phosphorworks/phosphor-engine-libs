// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngineRuntime/ScreenRenameRelease.h>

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

    /// Decides when the held settings signals of a screen rename of
    /// @p runtime go. The rename handler releases them, or the workspace
    /// wiring does after the controller re-keys (initializeWorkspaces).
    /// teardownWorkspaces releases what is still owed when it drops the
    /// wiring. A child of the runtime, made at the first call
    /// (ScreenRenameRelease::of).
    static ScreenRenameRelease& release(EngineRuntime& runtime);
};

} // namespace PhosphorEngineRuntime
