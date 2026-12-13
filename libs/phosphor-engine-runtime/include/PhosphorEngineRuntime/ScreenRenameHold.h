// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengineruntime_export.h"

#include <QString>

namespace PhosphorEngineRuntime {

class Settings;

/// The settings side of a screen identifier flip. The identifier of an output
/// flips between its bare and its connector-qualified spelling when a monitor
/// of the same model connects or leaves. A settings change lays the outputs
/// out at once, so the caller moves every per-screen store of the output
/// first (rules, per-screen settings, per-output desktops) and lets the change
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
    /// screens to @p newPhysicalScreenId, the same identifier flip as
    /// Settings::renameVirtualScreenConfig, and the output pin of each named
    /// workspace. An entry already under the new id is replaced. Emits the
    /// change signal of each store that changed, the snapping signal when a
    /// gap moved, and settingsChanged once. Between begin and end, the
    /// signals wait for end.
    static void renamePerScreenSettings(Settings& settings, const QString& oldPhysicalScreenId,
                                        const QString& newPhysicalScreenId);

    /// Hold the change signals of a screen identifier flip until end. The
    /// held signals are those of renamePerScreenSettings, of
    /// Settings::setWorkspacesNamedEntries, the settingsChanged of
    /// Settings::renameVirtualScreenConfig and the gap re-sync of a rule
    /// write. Calls nest. The outermost call reads what another process
    /// saved. The settingsChanged and per-screen signals of that reload are
    /// held too.
    static void begin(Settings& settings);
    /// Emit, once each, the signals held since the outermost begin. An end
    /// with no open begin does nothing.
    static void end(Settings& settings);
};

} // namespace PhosphorEngineRuntime
