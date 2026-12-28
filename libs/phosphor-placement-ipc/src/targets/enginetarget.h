// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorIpc/IpcCallContext.h>
#include <PhosphorIpc/IpcAccess.h>

#include <QJsonObject>
#include <QLatin1StringView>
#include <QObject>
#include <QString>
#include <QTimer>

#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

namespace PhosphorEngineRuntime {
class EngineRuntime;
}

namespace PhosphorPlacementIpc {

/// Why an action did not happen.
struct Refusal
{
    /// The code of the error
    QString code;
    QString message;
    /// The word of the engine for it, or empty
    QString reason = {};
};

template<typename T>
using Outcome = std::expected<T, Refusal>;

/// The message for a file that was not written. @p fileInUse is the file when another program held its lock, else
/// empty. Another reason has the text @p other.
QString notWritten(const QString& fileInUse, const QString& other);

/// A target whose state comes from the engine. It lives a little longer than its
/// use of the engine, because a call of it can run when the engine stops.
class EngineTarget : public QObject, protected PhosphorIpc::IpcCallContext
{
public:
    explicit EngineTarget(PhosphorEngineRuntime::EngineRuntime* runtime)
        : m_runtime(runtime)
        , m_watch(std::make_unique<QObject>())
    {
        m_timer.setSingleShot(true);
        m_timer.setInterval(0);
        m_timer.callOnTimeout(this, [this] {
            refreshAwaited();
        });
    }

    /// @p check tells whether a client waits for the event, or for any event of
    /// this target when the name is empty. Without one, no client does.
    void setSubscriberCheck(std::function<bool(QLatin1StringView event)> check)
    {
        m_hasSubscribers = std::move(check);
    }
    /// A client waits for an event now. What changed before, it gets too.
    void subscriberCame()
    {
        startTimer();
    }

    /// The connection of a client closed. What it holds goes away.
    virtual void connectionClosed(quint64 connection)
    {
        Q_UNUSED(connection)
    }
    /// The target leaves its routers. What any connection holds goes away.
    virtual void releaseAll()
    {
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
    /// Emits the signals for what changed since the last time. Each query first does
    /// this for what it reads, so that the next event tells what changed after its
    /// answer.
    virtual void refresh() = 0;
    /// Runs after the signals of the engine. It reads nothing without a client that
    /// waits for the events. The next query, or the next subscriber, gets the change.
    virtual void refreshAwaited()
    {
        if (hasSubscribers()) {
            refresh();
        }
    }
    [[nodiscard]] bool hasSubscribers(QLatin1StringView event = {}) const
    {
        return m_hasSubscribers && m_hasSubscribers(event);
    }
    /// For the debug log: each read of the engine.
    static void logRead(const char* part);

    /// Null after close().
    [[nodiscard]] PhosphorEngineRuntime::EngineRuntime* engine() const
    {
        return m_runtime;
    }
    /// One refreshAwaited() follows the signals of one turn of the event loop.
    template<typename Sender, typename Signal>
    void watch(Sender* sender, Signal signal)
    {
        connect(sender, signal, m_watch.get(), [this] {
            m_timer.start();
        });
    }
    /// Runs @p function in the signal, with its arguments.
    template<typename Sender, typename Signal, typename Function>
    void watch(Sender* sender, Signal signal, Function&& function)
    {
        connect(sender, signal, m_watch.get(), std::forward<Function>(function));
    }
    void startTimer()
    {
        m_timer.start();
    }
    void stopTimer()
    {
        m_timer.stop();
    }

    /// The screen with the ID, or the one with the focus for an empty one. Fails
    /// the call with NO_SCREEN and gives nothing when windows cannot go on it.
    std::optional<QString> screenArgument(const QString& screen);
    static PhosphorIpc::IpcErrorInfo noScreenInfo();
    /// The monitor with the ID, or the one with the focus for an empty one. Fails
    /// the call for a part of a monitor, or when there is no such monitor.
    std::optional<QString> monitorArgument(const QString& screen);
    /// Fails the running call. The result is an empty object, for the method.
    QJsonObject fail(const char* code, const QString& message, const QJsonObject& detail = {});
    QJsonObject fail(const Refusal& refusal);
    /// INVALID_ARG, with the place of the wrong value.
    QJsonObject failArgument(const QString& argument, const QString& message, int index = -1, const QString& path = {});

private:
    PhosphorEngineRuntime::EngineRuntime* m_runtime;
    // The receiver of the signals from the engine.
    std::unique_ptr<QObject> m_watch;
    QTimer m_timer;
    std::function<bool(QLatin1StringView)> m_hasSubscribers;
};

} // namespace PhosphorPlacementIpc
