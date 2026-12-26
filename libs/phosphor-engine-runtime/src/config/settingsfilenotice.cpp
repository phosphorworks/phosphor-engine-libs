// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "config/settingsfilenotice.h"

#include <PhosphorEngineRuntime/ConfigLogging.h>

#include <QFileInfo>

#include <algorithm>

namespace PhosphorEngineRuntime {

using PhosphorFsLoader::settingsFileMessage;
using PhosphorFsLoader::SettingsFileMistake;
using PhosphorFsLoader::SettingsFileWatcher;

SettingsFileNotice::SettingsFileNotice(const QString& path, Checks checks, QObject* parent)
    : QObject(parent)
    , m_watcher(path)
    , m_checks(std::move(checks))
{
    connect(&m_watcher, &SettingsFileWatcher::settingsRead, this, [this](const QJsonObject& content) {
        const QStringList reasons = m_checks.mistakes ? m_checks.mistakes(content) : QStringList();
        const bool isOwn = m_checks.takeOwnWrite && m_checks.takeOwnWrite(content);
        // The program can have corrected some of them.
        const bool isKnown = isOwn && std::ranges::all_of(reasons, [this](const QString& reason) {
                                 return m_known.contains(reason);
                             });
        m_known = reasons;
        tell(isKnown ? QString() : settingsFileMessage(m_watcher.path(), reasons, m_fallback));
    });
    connect(&m_watcher, &SettingsFileWatcher::mistakeFound, this, [this](const SettingsFileMistake& mistake) {
        m_known.clear();
        tell(settingsFileMessage(m_watcher.path(), mistake, m_fallback));
    });
    // The user removed it, which means the defaults.
    connect(&m_watcher, &SettingsFileWatcher::fileRemoved, this, [this] {
        m_known.clear();
        tell({});
    });
}

void SettingsFileNotice::start()
{
    if (!QFileInfo::exists(m_watcher.path())) {
        // The first save of the file comes later, and the program then has its current values.
        m_fallback = PhosphorFsLoader::SettingsFallback::Current;
        updateHold();
        return;
    }
    // Also when the program does not follow its files, because it reads them now.
    m_isChecking = true;
    // In this order, a held watcher reads one time: when the hold ends.
    m_watcher.recheck();
    updateHold();
}

void SettingsFileNotice::setHeld(bool held)
{
    m_isHeld = held;
    updateHold();
}

void SettingsFileNotice::setFollowing(bool follows)
{
    m_isFollowing = follows;
    updateHold();
}

void SettingsFileNotice::checkOnce()
{
    if (m_isFollowing) {
        return;
    }
    m_isChecking = true;
    // In this order, a held watcher reads one time: when the hold ends.
    m_watcher.recheck();
    updateHold();
}

void SettingsFileNotice::setDebounceInterval(int ms)
{
    m_watcher.setDebounceInterval(ms);
}

void SettingsFileNotice::updateHold()
{
    m_watcher.setHeld(m_isHeld || !(m_isFollowing || m_isChecking));
}

void SettingsFileNotice::tell(const QString& message)
{
    m_fallback = PhosphorFsLoader::SettingsFallback::Current;
    if (std::exchange(m_isChecking, false)) {
        updateHold();
    }
    if (!message.isEmpty()) {
        qCWarning(lcConfig) << m_watcher.path() << message;
        Q_EMIT mistakeFound(message);
    }
}

} // namespace PhosphorEngineRuntime
