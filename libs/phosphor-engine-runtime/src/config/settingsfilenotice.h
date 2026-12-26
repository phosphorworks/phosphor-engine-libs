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
#include <optional>
#include <utility>

namespace PhosphorEngineRuntime {

/// Tells the user about each faulty save of one settings file. It only reads the file. Who uses the settings follows
/// the file by itself.
class SettingsFileNotice : public QObject
{
    Q_OBJECT

public:
    /// The place of a wrong value, or of what is there instead of an object. The reason of one value can change with
    /// each save.
    struct Place
    {
        /// The names from the root to it
        QStringList path;
        /// Whether each value in it is wrong too. It is false for an object that can also have good values.
        bool isWhole = true;

        [[nodiscard]] bool contains(const Place& other) const;
    };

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
        Place place = {};
        Remedy remedy = Remedy::LastValue;
        /// The wrong entry of a list. A save can change its number, and so the reason.
        QJsonValue entry = QJsonValue::Undefined;

        [[nodiscard]] bool isSame(const Mistake& other) const
        {
            return remedy == other.remedy && entry == other.entry && (!entry.isUndefined() || reason == other.reason);
        }
    };

    struct Checks
    {
        std::function<QList<Mistake>(const QJsonObject& content)> mistakes;
        /// Whether the program itself wrote this content since the last call. A mistake that the user knows and that
        /// the program left in the file gets no second message.
        std::function<bool(const QJsonObject& content)> takeOwnWrite;
        /// The program takes nothing from a larger file. 0 is no limit.
        qint64 maxBytes = 0;
    };

    SettingsFileNotice(const QString& path, Checks checks, QObject* parent = nullptr);

    /// Looks at the file for the first time. Its message says that the program uses the defaults, or that it leaves an
    /// entry out. After noteRead(), it says that the program keeps the current values.
    void start();
    /// While it is held, it gives no message. After that it tells a mistake that is still there, also one that was
    /// ready to go when the hold started.
    void setHeld(bool held);
    /// The program read the file, with wrong values at these places. So it has current values, and the
    /// next message does not say that it uses the defaults. Only a value that was wrong in each read has its default.
    /// Later messages say "current" for it too. This object does not see a read before start() or during a hold.
    void noteRead(const QList<Place>& wrongValues = {});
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
    [[nodiscard]] bool isTooLarge() const;
    void refuseSize();
    void tell(const QStringList& messages);
    void sendPending();

    PhosphorFsLoader::SettingsFileWatcher m_watcher;
    Checks m_checks;
    PhosphorFsLoader::SettingsFallback m_fallback = PhosphorFsLoader::SettingsFallback::Defaults;
    /// The values that were wrong in each read before the first message. None before the first read, and empty after
    /// the message, which told of the defaults.
    std::optional<QList<Place>> m_neverGood;
    /// What these two were for m_pending
    PhosphorFsLoader::SettingsFallback m_pendingFallback = PhosphorFsLoader::SettingsFallback::Defaults;
    std::optional<QList<Place>> m_pendingNeverGood;
    /// The messages that go in the next turn of the event loop
    QStringList m_pending;
    /// The mistakes of the last content
    QList<Mistake> m_known;
    bool m_isHeld = false;
    bool m_isFollowing = true;
    bool m_isChecking = false;
};

} // namespace PhosphorEngineRuntime
