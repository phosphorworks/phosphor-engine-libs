// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "enginetarget.h"

#include <PhosphorEngine/InteractiveResize.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorZones/AssignmentEntry.h>

#include <QList>
#include <QObject>
#include <QPoint>
#include <QString>

#include <initializer_list>

namespace PhosphorEngineRuntime {
class EngineRuntime;
}

// The actions of the targets `placement` and `strip`, done by the engine. The
// services of the engine are quiet when they refuse an action, so each function
// here finds out whether it happened.

namespace PhosphorPlacementIpc {

/// Listens to what the engine tells the user while an action runs.
class ActionWatch
{
public:
    explicit ActionWatch(const PhosphorEngineRuntime::EngineRuntime& engine);
    Q_DISABLE_COPY_MOVE(ActionWatch)

    /// The last word of the engine was a failure.
    [[nodiscard]] bool isFailed() const
    {
        return m_isFailed;
    }
    [[nodiscard]] QString reason() const
    {
        return m_isFailed ? m_reason : QString();
    }
    /// The window that gets the focus, or empty.
    [[nodiscard]] QString activated() const
    {
        return m_activated;
    }

private:
    QObject m_receiver;
    bool m_isFailed = false;
    QString m_reason;
    QString m_activated;
};

using ScreenMode = PhosphorZones::AssignmentEntry::Mode;

/// The ID that the engine has for the window. `active` is the window with the
/// focus.
Outcome<QString> findWindow(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& windowId);
/// Refuses a screen in another mode than @p modes, or whose mode is off. An empty
/// @p modes list accepts any loaded placement mode. An action that places a
/// window is also refused where the user turned placement off.
Outcome<void> checkScreen(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& screen,
                          std::initializer_list<ScreenMode> modes, bool placesWindows = true);
/// Whether the user left the mode on, for all screens and for the desktop that the
/// screen shows.
bool isModeOn(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& screen, ScreenMode mode);
/// checkScreen() for the screen of the window, which the user must not drag. The
/// result is the screen.
Outcome<QString> checkWindow(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& windowId,
                             std::initializer_list<ScreenMode> modes);

Outcome<void> setFloating(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& windowId, bool floating);
/// @p zone is a number from 1 or an ID. An empty @p screen is the screen of the
/// window, or the one that has the ID.
Outcome<void> moveToZone(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& windowId,
                         const QString& zone, const QString& screen);
Outcome<void> swapWindows(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& windowId,
                          const QString& otherWindowId);
Outcome<void> restoreFocusedSize(const PhosphorEngineRuntime::EngineRuntime& engine);
Outcome<void> promoteWindow(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& windowId);
/// The window that gets the focus. @p direction is a side, `next` or `previous`.
Outcome<QString> focusInDirection(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& direction,
                                  const QString& screen);
Outcome<void> resizeStep(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& windowId,
                         PhosphorEngine::ResizeEdges edges, const QPoint& delta);
Outcome<void> snapAllWindows(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& screen);
Outcome<void> resnapWindows(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& screen);
Outcome<void> retileWindows(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& screen);
/// The new mode of the screen.
Outcome<ScreenMode> toggleTiling(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& screen);

/// The answer for a choice of a mode that did not work.
Refusal refusalOf(const PhosphorEngineRuntime::EngineRuntime& engine,
                  PhosphorEngineRuntime::LayoutService::ModeChoiceFault fault, const QString& message);

/// A column of a screen, by its place from 0. It is -1 on a screen that does not
/// scroll.
struct StripPlace
{
    QString screen;
    int column = -1;
};

/// The actions with a @p screen need one that scrolls, and a @p delta is 1 or -1.
Outcome<void> focusColumn(const PhosphorEngineRuntime::EngineRuntime& engine, int column, const QString& screen);
/// At the end of the strip, the focus can go to the next monitor.
Outcome<StripPlace> focusNextColumn(const PhosphorEngineRuntime::EngineRuntime& engine, int delta,
                                    const QString& screen);
Outcome<void> moveColumn(const PhosphorEngineRuntime::EngineRuntime& engine, int from, int to, const QString& screen);
Outcome<void> moveToTab(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& windowId, int column);
/// Moves the view by the step of the settings.
Outcome<void> scrollStrip(const PhosphorEngineRuntime::EngineRuntime& engine, int delta, const QString& screen);
Outcome<void> scrollStripBy(const PhosphorEngineRuntime::EngineRuntime& engine, int pixels, const QString& screen);
/// The state of the maximize button of a window. `maximized` of a column tells it.
Outcome<void> toggleMaximizeToEdges(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& windowId);
/// The whole width of the strip with the gaps. The maximize button does not change.
Outcome<void> toggleMaximizeColumn(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& windowId);
Outcome<void> linkColumn(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& windowId, int delta);
Outcome<void> unlinkColumn(const PhosphorEngineRuntime::EngineRuntime& engine, const QString& windowId);

} // namespace PhosphorPlacementIpc
