// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengineruntime_export.h"

#include <QList>
#include <QObject>
#include <QPointer>

namespace PhosphorEngineRuntime {

class Settings;

/// Decides when the held settings signals of a screen id flip go
/// (ScreenRenameHold::begin, ScreenRenameHold::end).
///
/// The rename handler of the runtime calls begin() first and finish() when it
/// returns. With no workspace wiring, finish() releases the hold. When the
/// wiring at begin() is still the wiring at finish(), finish() leaves the
/// release to the wiring. Its slot of the same signal runs after the slot of
/// the workspace controller and calls releaseFromWiring(). So the controller
/// knows the new id before the held named workspace pins reach it.
///
/// A reload in begin() can build a new wiring. Qt does not call the slot of
/// that wiring in the current emission, because the slot was connected during
/// it. So finish() releases at once. When the wiring does not make an owed
/// release, a queued backstop makes it at the next pass of the event loop.
/// No slot of the signal may run an event loop of its own. releaseOwed()
/// makes every owed release, for a teardown of the wiring.
class PHOSPHORENGINERUNTIME_EXPORT ScreenRenameRelease : public QObject
{
    Q_OBJECT

public:
    explicit ScreenRenameRelease(QObject* parent = nullptr);

    /// The release that is a direct child of @p owner. Makes it at the first
    /// call.
    static ScreenRenameRelease& of(QObject& owner);
    /// The release that is a direct child of @p owner, or null.
    static ScreenRenameRelease* find(const QObject& owner);

    /// Open the hold of @p settings (it can be null) for one rename. Calls
    /// nest. @p wiring is the workspace wiring at the start, or null.
    void begin(Settings* settings, QObject* wiring);
    /// Close the rename of the matching begin(). @p wiring is the workspace
    /// wiring now. The release goes to the wiring only when it is the same
    /// live object as at begin().
    void finish(QObject* wiring);
    /// The slot of the workspace wiring: make one owed release.
    void releaseFromWiring();
    /// Make every owed release.
    void releaseOwed();
    /// The releases owed to the wiring.
    int owed() const;

private:
    struct Open
    {
        QPointer<Settings> settings;
        QPointer<QObject> wiring;
    };
    void scheduleBackstop();

    QList<Open> m_open;
    QList<QPointer<Settings>> m_owed;
};

} // namespace PhosphorEngineRuntime
