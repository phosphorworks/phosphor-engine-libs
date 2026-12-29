// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengineruntime_export.h"

#include <PhosphorZones/AssignmentEntry.h>

#include <QString>
#include <QStringList>

#include <functional>

namespace PhosphorEngine {
class PlacementModeRegistry;
}

namespace PhosphorEngineRuntime::EngineRouting {

using Mode = PhosphorZones::AssignmentEntry::Mode;

/// Where a window sits on a screen: the desktop and activity its context
/// resolves to there.
struct WindowPlace
{
    int desktop = 0;
    QString activity;
    /// On the desktop and activity the screen shows now.
    bool inView = true;
};

/// Legacy enum-based routing inputs kept for existing tests and callers.
struct Inputs
{
    /// The screen the tracking service has the window on; empty when none.
    std::function<QString(const QString& windowId)> trackedScreen;
    /// The desktop and activity the window's own context resolves to on a
    /// screen (its own desktop, span or stickiness, else the screen's current).
    std::function<WindowPlace(const QString& windowId, const QString& screenId)> placeOnScreen;
    /// The mode a (screen, desktop, activity) context runs, as the router would
    /// answer it in view. Read for a window out of view, where liveMode cannot speak.
    std::function<Mode(const QString& screenId, int desktop, const QString& activity)> configuredMode;
    /// The mode a screen runs now. Answers for the context in view only.
    std::function<Mode(const QString& screenId)> liveMode;
    /// Where the autotile or scroll engine holds the window in the context in
    /// view; empty when it does not.
    std::function<QString(const QString& windowId)> autotileHeldScreen;
    std::function<QString(const QString& windowId)> scrollHeldScreen;
};

/// Registry-driven string ModeId routing inputs supporting arbitrary modes.
struct ModeRoutingInputs
{
    /// The screen the tracking service has the window on, or empty when none.
    std::function<QString(const QString& windowId)> trackedScreen;
    /// The desktop and activity the window's own context resolves to on a screen.
    std::function<WindowPlace(const QString& windowId, const QString& screenId)> placeOnScreen;
    /// The canonical ModeId a (screen, desktop, activity) context runs.
    std::function<QString(const QString& screenId, int desktop, const QString& activity)> configuredModeId;
    /// The canonical ModeId a screen runs now in view.
    std::function<QString(const QString& screenId)> liveModeId;
    /// Canonical ModeId of the first non-fallback engine holding @p windowId in
    /// view, or empty when none holds it.
    std::function<QString(const QString& windowId)> heldModeId;
    /// Fallback ModeId when no screen and no hold exist (empty when no fallback
    /// mode is registered).
    QString fallbackModeId;
};

/// Legacy enum mode resolution for @p windowId.
PHOSPHORENGINERUNTIME_EXPORT Mode windowEngineMode(const Inputs& inputs, const QString& windowId,
                                                   const QString& screenOverride = QString());

/// Registry-driven canonical ModeId resolution for @p windowId. A non-fallback
/// engine holding the window in view owns it. Otherwise the window's screen
/// mode decides, live when in view and configured when hidden.
PHOSPHORENGINERUNTIME_EXPORT QString windowEngineModeId(const ModeRoutingInputs& inputs, const QString& windowId,
                                                        const QString& screenOverride = QString());

/// The engine id a placement record uses for @p mode.
PHOSPHORENGINERUNTIME_EXPORT QString engineIdForMode(Mode mode);

/// The engine id a placement record uses for canonical @p modeId. Consults
/// @p registry first so instantiated engines provide their own engineId().
PHOSPHORENGINERUNTIME_EXPORT QString engineIdForModeId(const QString& modeId,
                                                       const PhosphorEngine::PlacementModeRegistry* registry = nullptr);

/// @p candidates (every engine's float list), each once, keeping only those
/// @p isFloating answers true for: the owning engine's float verdict.
PHOSPHORENGINERUNTIME_EXPORT QStringList ownedFloatingWindows(QStringList candidates,
                                                              const std::function<bool(const QString&)>& isFloating);

} // namespace PhosphorEngineRuntime::EngineRouting
