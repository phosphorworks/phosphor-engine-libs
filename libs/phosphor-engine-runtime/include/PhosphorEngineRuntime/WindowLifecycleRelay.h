// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengineruntime_export.h"

#include <QObject>
#include <QString>
#include <QStringList>

namespace PhosphorEngineRuntime {

/// In-process notices of a window's close and of a prune sweep, for the
/// sibling adaptors that keep their own per-window state, and of the effect's
/// per-output-desktops mode and per-screen desktop reports, for the
/// dynamic-workspaces feature. A plain
/// QObject, not an adaptor signal, so none of these reaches the session bus.
class PHOSPHORENGINERUNTIME_EXPORT WindowLifecycleRelay : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

Q_SIGNALS:
    /// Emitted once by WindowTracker::windowClosed after its teardown.
    void windowClosed(const QString& windowId);
    /// The instance ids alive at a WindowTracker::pruneStaleWindows sweep.
    void stalePruned(const QStringList& aliveInstances);
    /// The effect's per-output-desktops report moved
    /// (WindowTracker::reportPerOutputDesktopsMode). Change-gated: a
    /// subscriber that connects after the effect reported hears nothing and
    /// reads WindowTracker::perOutputDesktopsMode() for the answer.
    void perOutputDesktopsModeReported(bool enabled);
};

} // namespace PhosphorEngineRuntime
