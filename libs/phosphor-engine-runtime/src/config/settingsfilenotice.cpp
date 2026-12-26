// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "config/settingsfilenotice.h"

#include <PhosphorEngineRuntime/ConfigLogging.h>
#include <PhosphorEngineRuntime/RuntimeI18n.h>

#include <QFileInfo>
#include <QPointer>
#include <QTimer>

#include <algorithm>

namespace PhosphorEngineRuntime {

using PhosphorFsLoader::SettingsFallback;
using PhosphorFsLoader::settingsFileMessage;
using PhosphorFsLoader::SettingsFileMistake;
using PhosphorFsLoader::SettingsFileWatcher;

bool SettingsFileNotice::Place::contains(const Place& other) const
{
    if (!isWhole) {
        return path == other.path;
    }
    return path.size() <= other.path.size() && std::ranges::equal(path, other.path.first(path.size()));
}

SettingsFileNotice::SettingsFileNotice(const QString& path, Checks checks, QObject* parent)
    : QObject(parent)
    , m_watcher(path)
    , m_checks(std::move(checks))
{
    connect(&m_watcher, &SettingsFileWatcher::settingsRead, this, [this](const QJsonObject& content) {
        if (isTooLarge()) {
            refuseSize();
            return;
        }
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
        const auto fallbackOf = [this](const Mistake& mistake) {
            switch (mistake.remedy) {
            case Mistake::Remedy::LastVersion:
                return SettingsFallback::Current;
            case Mistake::Remedy::LeaveOut:
                return SettingsFallback::LeftOut;
            case Mistake::Remedy::LastValue:
                if (m_neverGood) {
                    const bool isDefault = std::ranges::any_of(*m_neverGood, [&mistake](const Place& place) {
                        return place.contains(mistake.place);
                    });
                    return isDefault ? SettingsFallback::Defaults : SettingsFallback::Current;
                }
                break;
            case Mistake::Remedy::RefuseFile:
                break;
            }
            return m_fallback;
        };
        const auto message = [this, &mistakes, &fallbackOf](SettingsFallback fallback) {
            QStringList reasons;
            for (const Mistake& mistake : mistakes) {
                if (fallbackOf(mistake) == fallback) {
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
        tell({message(SettingsFallback::Defaults), message(SettingsFallback::Current),
              message(SettingsFallback::LeftOut)});
    });
    connect(&m_watcher, &SettingsFileWatcher::mistakeFound, this, [this](const SettingsFileMistake& mistake) {
        // The program does not look into a file that is too large.
        if (isTooLarge()) {
            refuseSize();
            return;
        }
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
        m_neverGood = m_pendingNeverGood;
        // Also when the program stops following its files during the hold.
        m_isChecking = true;
        updateHold();
        m_watcher.recheck();
        return;
    }
    updateHold();
}

bool SettingsFileNotice::isTooLarge() const
{
    return m_checks.maxBytes > 0 && QFileInfo(m_watcher.path()).size() > m_checks.maxBytes;
}

void SettingsFileNotice::refuseSize()
{
    m_known.clear();
    tell({settingsFileMessage(m_watcher.path(), SettingsFileMistake{.reason = RuntimeI18n::tr("the file is too large")},
                              m_fallback)});
}

void SettingsFileNotice::noteRead(const QList<Place>& wrongValues)
{
    m_fallback = SettingsFallback::Current;
    if (!m_neverGood) {
        m_neverGood = wrongValues;
        return;
    }
    // Of an object that is wrong as a whole and a value in it, only the value was wrong in both reads.
    QList<Place> stillWrong;
    const auto add = [&stillWrong](const Place& place) {
        if (!std::ranges::contains(stillWrong, place.path, &Place::path)) {
            stillWrong.append(place);
        }
    };
    for (const Place& before : std::as_const(*m_neverGood)) {
        for (const Place& now : wrongValues) {
            if (before.path == now.path) {
                add({.path = now.path, .isWhole = before.isWhole && now.isWhole});
            } else if (before.contains(now)) {
                add(now);
            } else if (now.contains(before)) {
                add(before);
            }
        }
    }
    m_neverGood = stillWrong;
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
    const std::optional<QList<Place>> neverGood = std::exchange(m_neverGood, QList<Place>());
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
        m_pendingNeverGood = neverGood;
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
