// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>
#include <QTimer>

#include <memory>

namespace PhosphorEngineRuntime {
class EngineRuntime;
}

namespace PhosphorPlacementIpc {

/// A target whose state comes from the engine. It lives a little longer than its
/// use of the engine, because a call of it can run when the engine stops.
class EngineTarget : public QObject
{
public:
    explicit EngineTarget(PhosphorEngineRuntime::EngineRuntime* runtime)
        : m_runtime(runtime)
        , m_watch(std::make_unique<QObject>())
    {
        m_timer.setSingleShot(true);
        m_timer.setInterval(0);
        m_timer.callOnTimeout(this, [this] {
            refresh();
        });
    }

    /// Ends each connection from the engine. No refresh() comes after it.
    void close()
    {
        m_watch.reset();
        m_timer.stop();
        m_runtime = nullptr;
        disconnect();
    }

protected:
    /// Emits the signals for what changed since the last time. Each query calls it
    /// first, so that the next event tells what changed after its answer.
    virtual void refresh() = 0;

    /// Null after close().
    [[nodiscard]] PhosphorEngineRuntime::EngineRuntime* engine() const
    {
        return m_runtime;
    }
    /// One refresh() follows the signals of one turn of the event loop.
    template<typename Sender, typename Signal>
    void watch(Sender* sender, Signal signal)
    {
        connect(sender, signal, m_watch.get(), [this] {
            m_timer.start();
        });
    }
    void stopTimer()
    {
        m_timer.stop();
    }

private:
    PhosphorEngineRuntime::EngineRuntime* m_runtime;
    // The receiver of the signals from the engine.
    std::unique_ptr<QObject> m_watch;
    QTimer m_timer;
};

} // namespace PhosphorPlacementIpc
