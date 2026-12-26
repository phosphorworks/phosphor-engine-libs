// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorFsLoader/SettingsFile.h>
#include <PhosphorFsLoader/SettingsFileWatcher.h>

#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <utility>

namespace PhosphorEngineRuntime {

/// Tells the user about each faulty save of one settings file. It only reads the file. Who uses the settings follows
/// the file by itself.
class SettingsFileNotice : public QObject
{
    Q_OBJECT

public:
    /// A mistake in a file that can be read
    struct Mistake
    {
        /// What the program does without the wrong part
        enum class Remedy {
            /// It uses the value from before, or the default at the start.
            LastValue,
            /// It keeps the version from before, also when nobody told a mistake yet.
            LastVersion,
            /// It leaves the entry of a list out.
            LeaveOut,
            /// It takes nothing from the file. No other mistake counts then.
            RefuseFile,
        };

        QString reason;
        Remedy remedy = Remedy::LastValue;
        /// The wrong entry of a list. A save can change its number, and so the reason.
        QJsonValue entry = QJsonValue::Undefined;

        [[nodiscard]] bool isSame(const Mistake& other) const
        {
            return entry == other.entry && (!entry.isUndefined() || reason == other.reason);
        }
    };

    struct Checks
    {
        std::function<QList<Mistake>(const QJsonObject& content)> mistakes;
        /// Whether the program itself wrote this content since the last call. A mistake that the user knows and that
        /// the program left in the file gets no second message.
        std::function<bool(const QJsonObject& content)> takeOwnWrite;
    };

    SettingsFileNotice(const QString& path, Checks checks, QObject* parent = nullptr);

    /// Looks at the file for the first time. Its message says that the program uses the defaults, or that it leaves an
    /// entry out.
    void start();
    /// While it is held, it gives no message. After that it tells a mistake that is still there, also one that was
    /// ready to go when the hold started.
    void setHeld(bool held);
    /// The program read the file with no mistake, so the next message does not say that it uses the defaults. During a
    /// hold, this object does not see such a read.
    void setHasCurrentValues();
    /// Off while the program does not follow its files. It then gives no message for a change.
    void setFollowing(bool follows);
    /// Looks at the file one time, also while it does not follow it.
    void checkOnce();
    void setDebounceInterval(int ms);

Q_SIGNALS:
    /// A save can give one message for the parts that have a value from before, and one for the entries that the
    /// program leaves out. It never comes during a call of this object, and a slot can delete the object.
    void mistakeFound(const QString& message);

private:
    void updateHold();
    void tell(const QStringList& messages);
    void sendPending();

    PhosphorFsLoader::SettingsFileWatcher m_watcher;
    Checks m_checks;
    PhosphorFsLoader::SettingsFallback m_fallback = PhosphorFsLoader::SettingsFallback::Defaults;
    /// What m_fallback was for m_pending
    PhosphorFsLoader::SettingsFallback m_pendingFallback = PhosphorFsLoader::SettingsFallback::Defaults;
    /// The messages that go in the next turn of the event loop
    QStringList m_pending;
    /// The mistakes of the last content
    QList<Mistake> m_known;
    bool m_isHeld = false;
    bool m_isFollowing = true;
    bool m_isChecking = false;
};

} // namespace PhosphorEngineRuntime
