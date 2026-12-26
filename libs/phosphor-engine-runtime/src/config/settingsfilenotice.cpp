// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "config/settingsfilenotice.h"

#include <PhosphorEngineRuntime/ConfigLogging.h>

#include <QFileInfo>
#include <QPointer>
#include <QTimer>

#include <algorithm>

namespace PhosphorEngineRuntime {

using PhosphorFsLoader::SettingsFallback;
using PhosphorFsLoader::settingsFileMessage;
using PhosphorFsLoader::SettingsFileMistake;
using PhosphorFsLoader::SettingsFileWatcher;

SettingsFileNotice::SettingsFileNotice(const QString& path, Checks checks, QObject* parent)
    : QObject(parent)
    , m_watcher(path)
    , m_checks(std::move(checks))
{
    connect(&m_watcher, &SettingsFileWatcher::settingsRead, this, [this](const QJsonObject& content) {
        const QList<Mistake> mistakes = m_checks.mistakes ? m_checks.mistakes(content) : QList<Mistake>();
        const bool isOwn = m_checks.takeOwnWrite && m_checks.takeOwnWrite(content);
        const QList<Mistake> known = std::exchange(m_known, mistakes);
        // The program can have corrected some of them.
        if (isOwn && std::ranges::all_of(mistakes, [&known](const Mistake& mistake) {
                return std::ranges::any_of(known, [&mistake](const Mistake& other) {
                    return mistake.isSame(other);
                });
            })) {
            tell({});
            return;
        }
        const auto message = [this, &mistakes](Mistake::Remedy remedy, SettingsFallback fallback) {
            QStringList reasons;
            for (const Mistake& mistake : mistakes) {
                if (mistake.remedy == remedy) {
                    reasons.append(mistake.reason);
                }
            }
            return settingsFileMessage(m_watcher.path(), reasons, fallback);
        };
        const auto refusal = std::ranges::find(mistakes, Mistake::Remedy::RefuseFile, &Mistake::remedy);
        if (refusal != mistakes.end()) {
            tell({settingsFileMessage(m_watcher.path(), SettingsFileMistake{.reason = refusal->reason}, m_fallback)});
            return;
        }
        tell({message(Mistake::Remedy::LastValue, m_fallback),
              message(Mistake::Remedy::LastVersion, SettingsFallback::Current),
              message(Mistake::Remedy::LeaveOut, SettingsFallback::LeftOut)});
    });
    connect(&m_watcher, &SettingsFileWatcher::mistakeFound, this, [this](const SettingsFileMistake& mistake) {
        m_known.clear();
        tell({settingsFileMessage(m_watcher.path(), mistake, m_fallback)});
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
    if (held && !m_pending.isEmpty()) {
        // The end of the hold reads the file again, as if nobody told these mistakes.
        m_pending.clear();
        m_known.clear();
        m_fallback = m_pendingFallback;
        // Also when the program stops following its files during the hold.
        m_isChecking = true;
        updateHold();
        m_watcher.recheck();
        return;
    }
    updateHold();
}

void SettingsFileNotice::setHasCurrentValues()
{
    m_fallback = SettingsFallback::Current;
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

void SettingsFileNotice::tell(const QStringList& messages)
{
    const SettingsFallback fallback = std::exchange(m_fallback, SettingsFallback::Current);
    if (std::exchange(m_isChecking, false)) {
        updateHold();
    }
    const bool isWaiting = !m_pending.isEmpty();
    for (const QString& message : messages) {
        if (!message.isEmpty()) {
            m_pending.append(message);
        }
    }
    if (!isWaiting && !m_pending.isEmpty()) {
        m_pendingFallback = fallback;
        QTimer::singleShot(0, this, &SettingsFileNotice::sendPending);
    }
}

void SettingsFileNotice::sendPending()
{
    // A slot can start a hold or delete this object.
    const QPointer<SettingsFileNotice> guard(this);
    while (guard && !m_pending.isEmpty()) {
        const QString message = m_pending.takeFirst();
        qCWarning(lcConfig) << m_watcher.path() << message;
        Q_EMIT mistakeFound(message);
    }
}

} // namespace PhosphorEngineRuntime
