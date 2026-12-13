// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengineruntime_export.h"

#include <QString>

namespace PhosphorEngineRuntime {

class Settings;

/// The settings side of a screen id flip. The id of an output flips between
/// its bare and its connector-qualified form when a second monitor of the
/// same model connects or disconnects. A settings change lays the outputs out
/// at once, so the caller moves every per-screen store of the output first
/// (rules, per-screen settings, per-output desktops) and lets the change
/// signals go after that.
///
/// Static functions on a type of its own, so that Settings keeps its ABI on
/// this release branch. The hold state is kept per Settings object, outside
/// it.
class PHOSPHORENGINERUNTIME_EXPORT ScreenRenameHold
{
public:
    ScreenRenameHold() = delete;

    /// Move the per-screen overrides (zone selector, strip selector, tiling
    /// with the gaps, scrolling) of @p oldPhysicalScreenId and its virtual
    /// screens to @p newPhysicalScreenId, the same id flip as
    /// Settings::renameVirtualScreenConfig, and the output pin of each named
    /// workspace. An entry already under the new id is replaced. Emits the
    /// change signal of each store that changed, the snapping signal when a
    /// gap moved, and settingsChanged once. Between begin and end, the
    /// signals wait for end. The move is in memory only: the caller saves
    /// (Settings::save) after it.
    static void renamePerScreenSettings(Settings& settings, const QString& oldPhysicalScreenId,
                                        const QString& newPhysicalScreenId);

    /// Hold the change signals of a screen id flip until end. While a hold is
    /// open, these signals wait:
    /// - the signals of renamePerScreenSettings and of every
    ///   Settings::setWorkspacesNamedEntries;
    /// - the settingsChanged of Settings::renameVirtualScreenConfig;
    /// - the gap re-sync of a rule write;
    /// - the settingsChanged, per-screen, virtual-screen and disable-list
    ///   signals of every reload, and the signals of every disable-list write.
    /// The signals of the other properties and the virtualScreenConfigsChanged
    /// of Settings::renameVirtualScreenConfig go at once. Calls nest. When
    /// the backend has no unsaved writes, the outermost call reads the store
    /// again. It adopts the keys that another process saved, the named
    /// workspace list among them. It merges the per-screen overrides and the
    /// virtual screens with the file and keeps their unsaved edits. It does
    /// not read the rules again.
    static void begin(Settings& settings);
    /// Emit, once each, the signals held since the outermost begin. A rule
    /// rename can change the disable lists of a mode, so
    /// disabledMonitorsChanged, disabledDesktopsChanged and
    /// disabledActivitiesChanged go for each mode whose list changed. An end
    /// with no open begin does nothing.
    static void end(Settings& settings);
};

} // namespace PhosphorEngineRuntime
