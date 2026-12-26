// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorFsLoader/SettingsFile.h>
#include <PhosphorFsLoader/SettingsFileWatcher.h>

#include <QJsonObject>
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
    struct Checks
    {
        /// One reason for each wrong value in a file that can be read
        std::function<QStringList(const QJsonObject& content)> mistakes;
        /// Whether the program itself wrote this content since the last call. A mistake that the user knows and that
        /// the program left in the file gets no second message.
        std::function<bool(const QJsonObject& content)> takeOwnWrite;
    };

    SettingsFileNotice(const QString& path, Checks checks, QObject* parent = nullptr);

    /// Looks at the file for the first time. Its message says that the program uses the defaults.
    void start();
    /// While it is held, it gives no message. After that it tells a mistake that is still there.
    void setHeld(bool held);
    /// Off while the program does not follow its files. It then gives no message for a change.
    void setFollowing(bool follows);
    /// Looks at the file one time, also while it does not follow it.
    void checkOnce();
    void setDebounceInterval(int ms);

Q_SIGNALS:
    void mistakeFound(const QString& message);

private:
    void updateHold();
    void tell(const QString& message);

    PhosphorFsLoader::SettingsFileWatcher m_watcher;
    Checks m_checks;
    PhosphorFsLoader::SettingsFallback m_fallback = PhosphorFsLoader::SettingsFallback::Defaults;
    /// The wrong values of the last content
    QStringList m_known;
    bool m_isHeld = false;
    bool m_isFollowing = true;
    bool m_isChecking = false;
};

} // namespace PhosphorEngineRuntime
