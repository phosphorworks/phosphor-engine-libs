// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "screenhelper.h"

#include "placementsettingsnamespace.h"
#include "screenprovider.h"
#include "utils/placementipcclient.h"

#include <PhosphorEngineRuntime/ConfigLogging.h>
#include <PhosphorEngineRuntime/ISettings.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorPlacementIpc/Names.h>

#include <QJsonArray>

#include <utility>

namespace PhosphorPlacementSettings {

namespace {

/// The same wait the layout reload coalesces over: long enough to fold the
/// per-screen burst one mode change or rotation produces, short enough that
/// the list still reads as live.
constexpr int ScreenRefreshCoalesceMs = 50;

/// screenInfoListToVariantList's maps with the device-pixel size added.
QVariantList screenMaps(const QList<PhosphorScreens::ScreenInfo>& infos)
{
    QVariantList maps = PhosphorScreens::screenInfoListToVariantList(infos);
    for (qsizetype i = 0; i < maps.size() && i < infos.size(); ++i) {
        const PhosphorScreens::ScreenInfo& info = infos.at(i);
        if (info.pixelSize.width() <= 0 || info.pixelSize.height() <= 0) {
            continue;
        }
        QVariantMap map = maps.at(i).toMap();
        map[QStringLiteral("pixelWidth")] = info.pixelSize.width();
        map[QStringLiteral("pixelHeight")] = info.pixelSize.height();
        map[QStringLiteral("pixelSizeKnown")] = info.pixelSizeKnown;
        maps[i] = map;
    }
    return maps;
}

} // namespace

ScreenHelper::ScreenHelper(ISettings* settings, QObject* parent, PlacementIpcClient* ipc)
    : QObject(parent)
    , m_settings(settings)
    , m_ipc(ipc)
    , m_screens(screenMaps(qtFallbackScreens()))
{
    m_refreshTimer.setSingleShot(true);
    m_refreshTimer.setInterval(ScreenRefreshCoalesceMs);
    connect(&m_refreshTimer, &QTimer::timeout, this, &ScreenHelper::refreshScreens);
}

ScreenHelper::~ScreenHelper()
{
    if (m_ipc && m_screensSub != 0) {
        m_ipc->unsubscribe(m_screensSub);
    }
}

QVariantList ScreenHelper::screens() const
{
    return m_screens;
}

void ScreenHelper::scheduleRefreshScreens()
{
    m_refreshTimer.start();
}

void ScreenHelper::refreshScreens()
{
    // A direct refresh supersedes one still waiting to coalesce.
    m_refreshTimer.stop();
    const quint64 gen = ++m_requestGen;

    if (!m_ipc || !m_ipc->isConnected()) {
        applyScreens(qtFallbackScreens(), true);
        return;
    }

    fetchScreensAsync(m_ipc, this, [this, gen](QList<PhosphorScreens::ScreenInfo> infos, bool fallback) {
        if (gen != m_requestGen) {
            return;
        }
        applyScreens(infos, fallback);
    });
}

void ScreenHelper::applyScreens(const QList<PhosphorScreens::ScreenInfo>& infos, bool fallback)
{
    QVariantList fresh = screenMaps(infos);
    if (fallback != m_daemonUnavailable) {
        m_daemonUnavailable = fallback;
        Q_EMIT daemonUnavailableChanged();
    }
    if (fresh == m_screens) {
        return;
    }
    m_screens = std::move(fresh);
    Q_EMIT screensChanged();
}

bool ScreenHelper::isMonitorDisabled(PhosphorZones::AssignmentEntry::Mode mode, const QString& screenName) const
{
    return isMonitorDisabledFor(m_settings, mode, screenName);
}

void ScreenHelper::setMonitorDisabled(PhosphorZones::AssignmentEntry::Mode mode, const QString& screenName,
                                      bool disabled)
{
    const bool ok = setMonitorDisabledFor(m_settings, mode, screenName, disabled, [this]() {
        Q_EMIT needsSave();
    });
    if (!ok) {
        Q_EMIT monitorDisableFailed(screenName);
    }
}

void ScreenHelper::connectToDaemonSignals()
{
    if (!m_ipc || m_connectedToIpc) {
        return;
    }
    m_connectedToIpc = true;
    m_screensSub = m_ipc->subscribe(PhosphorPlacementIpc::Target::Screens, PhosphorPlacementIpc::Event::Changed);
    connect(m_ipc, &PlacementIpcClient::ready, this, &ScreenHelper::refreshScreens);
    connect(m_ipc, &PlacementIpcClient::disconnected, this, [this](const QString&) {
        refreshScreens();
    });
    connect(m_ipc, &PlacementIpcClient::eventReceived, this,
            [this](const QString& target, const QString& signalName, const QJsonArray&) {
                if (target == PhosphorPlacementIpc::Target::Screens
                    && signalName == PhosphorPlacementIpc::Event::Changed) {
                    scheduleRefreshScreens();
                }
            });
}

} // namespace PhosphorPlacementSettings
