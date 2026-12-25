// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "screenprovider.h"

#include "placementsettingsnamespace.h"
#include "utils/placementipcclient.h"

#include <PhosphorEngineRuntime/ConfigLogging.h>
#include <PhosphorEngineRuntime/ISettings.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>
#include <PhosphorScreens/ScreenIdentity.h>

#include <QGuiApplication>
#include <QMetaObject>
#include <QPointer>
#include <QScreen>

#include <utility>

namespace PhosphorPlacementSettings {

namespace {

QScreen* findMatchingQScreen(const PhosphorPlacementIpc::ScreenInfo& monitor)
{
    if (!monitor.screen.isEmpty()) {
        if (QScreen* found = PhosphorScreens::ScreenIdentity::findByIdOrName(monitor.screen)) {
            return found;
        }
    }
    if (!monitor.output.isEmpty()) {
        for (QScreen* screen : QGuiApplication::screens()) {
            if (screen && screen->name() == monitor.output) {
                return screen;
            }
        }
    }
    return nullptr;
}

void populateVendorModel(PhosphorScreens::ScreenInfo& target, const PhosphorPlacementIpc::ScreenInfo& monitor,
                         QScreen* qscreen)
{
    if (qscreen) {
        target.manufacturer = qscreen->manufacturer();
        target.model = qscreen->model();
    }
    if (target.manufacturer.isEmpty() && target.model.isEmpty() && !monitor.name.isEmpty()
        && monitor.name != monitor.output) {
        target.model = monitor.name;
    }
}

} // namespace

QList<PhosphorScreens::ScreenInfo> qtFallbackScreens()
{
    QList<PhosphorScreens::ScreenInfo> result;
    QScreen* primaryScreen = QGuiApplication::primaryScreen();
    const QList<QScreen*> screens = QGuiApplication::screens();
    result.reserve(screens.size());
    for (QScreen* screen : screens) {
        if (!screen) {
            continue;
        }
        PhosphorScreens::ScreenInfo info;
        info.name = screen->name();
        info.isPrimary = (screen == primaryScreen);
        info.manufacturer = screen->manufacturer();
        info.model = screen->model();
        info.width = screen->geometry().width();
        info.height = screen->geometry().height();
        info.x = screen->geometry().x();
        info.y = screen->geometry().y();
        info.connectorName = screen->name();
        info.screenId = PhosphorScreens::ScreenIdentity::identifierFor(screen);
        result.append(std::move(info));
    }
    return result;
}

QList<PhosphorScreens::ScreenInfo> screensFromIpc(const QJsonArray& array)
{
    const QList<PhosphorPlacementIpc::ScreenInfo> monitors =
        PhosphorPlacementIpc::listFromJson<PhosphorPlacementIpc::ScreenInfo>(array);
    QList<PhosphorScreens::ScreenInfo> result;
    result.reserve(monitors.size());

    for (const PhosphorPlacementIpc::ScreenInfo& monitor : monitors) {
        QScreen* const qscreen = findMatchingQScreen(monitor);

        if (!monitor.parts.isEmpty()) {
            for (const PhosphorPlacementIpc::ScreenPart& part : monitor.parts) {
                PhosphorScreens::ScreenInfo info;
                info.name = part.screen;
                info.screenId = part.screen;
                info.connectorName = monitor.output;
                info.isPrimary = part.primary;
                info.x = part.geometry.x();
                info.y = part.geometry.y();
                info.width = part.geometry.width();
                info.height = part.geometry.height();
                info.pixelSize = part.pixelSize;
                info.pixelSizeKnown = part.pixelSizeKnown;
                populateVendorModel(info, monitor, qscreen);

                if (info.width <= 0 || info.height <= 0) {
                    qCWarning(lcConfig) << "ScreenProvider: IPC virtual screen" << part.screen
                                        << "returned non-positive geometry width=" << info.width
                                        << "height=" << info.height;
                }

                const int idx = PhosphorIdentity::VirtualScreenId::extractIndex(part.screen);
                if (idx >= 0) {
                    info.isVirtualScreen = true;
                    info.virtualIndex = idx;
                    info.virtualDisplayName = part.name;
                } else {
                    qCWarning(lcConfig) << "ScreenProvider: IPC virtual screen" << part.screen
                                        << "has invalid virtual screen id, demoting to physical";
                }
                result.append(std::move(info));
            }
            continue;
        }

        PhosphorScreens::ScreenInfo info;
        info.name = monitor.screen;
        info.screenId = monitor.screen;
        info.connectorName = monitor.output;
        info.isPrimary = monitor.primary;
        info.x = monitor.geometry.x();
        info.y = monitor.geometry.y();
        info.width = monitor.geometry.width();
        info.height = monitor.geometry.height();
        info.pixelSize = monitor.pixelSize;
        info.pixelSizeKnown = monitor.pixelSizeKnown;
        populateVendorModel(info, monitor, qscreen);

        if (info.width <= 0 || info.height <= 0) {
            qCWarning(lcConfig) << "ScreenProvider: IPC screen" << monitor.screen
                                << "returned non-positive geometry width=" << info.width << "height=" << info.height;
        }
        result.append(std::move(info));
    }
    return result;
}

void fetchScreensAsync(PlacementIpcClient* ipc, const QObject* context,
                       std::function<void(QList<PhosphorScreens::ScreenInfo> screens, bool daemonUnavailable)> callback)
{
    if (!callback) {
        return;
    }
    if (!ipc || !ipc->isConnected()) {
        if (context) {
            QPointer<const QObject> guard(context);
            QMetaObject::invokeMethod(
                const_cast<QObject*>(context),
                [guard, cb = std::move(callback)] {
                    if (!guard.isNull()) {
                        cb(qtFallbackScreens(), true);
                    }
                },
                Qt::QueuedConnection);
        } else {
            callback(qtFallbackScreens(), true);
        }
        return;
    }

    ipc->call(PhosphorPlacementIpc::Target::Screens, QLatin1StringView("list"), {}, context,
              [cb = std::move(callback)](const PhosphorIpc::IpcReply& reply) {
                  if (reply.isError() || !reply.result.isArray()) {
                      cb(qtFallbackScreens(), true);
                      return;
                  }
                  QList<PhosphorScreens::ScreenInfo> parsed = screensFromIpc(reply.result.toArray());
                  if (parsed.isEmpty()) {
                      cb(qtFallbackScreens(), true);
                      return;
                  }
                  cb(std::move(parsed), false);
              });
}

bool isMonitorDisabledFor(const ISettings* settings, PhosphorZones::AssignmentEntry::Mode mode,
                          const QString& screenName)
{
    return settings && settings->isMonitorDisabled(mode, screenName);
}

bool setMonitorDisabledFor(ISettings* settings, PhosphorZones::AssignmentEntry::Mode mode, const QString& screenName,
                           bool disabled, const std::function<void()>& onChanged)
{
    if (!settings || screenName.isEmpty()) {
        qCWarning(lcConfig) << "setMonitorDisabledFor: refusing to act —"
                            << "settings null:" << (settings == nullptr) << "screenName empty:" << screenName.isEmpty();
        return false;
    }

    QString id = PhosphorScreens::ScreenIdentity::idForName(screenName);
    if (id.isEmpty()) {
        qCWarning(lcConfig) << "setMonitorDisabledFor: unknown screen name" << screenName
                            << "— could not canonicalize to a screen id, refusing to write empty entry";
        return false;
    }
    QStringList list = settings->disabledMonitors(mode);

    if (disabled) {
        bool changed = false;
        if (id != screenName)
            changed = list.removeAll(screenName) > 0;
        if (!list.contains(id)) {
            list.append(id);
            changed = true;
        }
        if (changed) {
            if (!settings->setDisabledMonitors(mode, list))
                return false;
            if (onChanged)
                onChanged();
        }
    } else {
        bool changed = list.removeAll(id) > 0;
        if (id != screenName) {
            changed |= list.removeAll(screenName) > 0;
        }
        if (changed) {
            if (!settings->setDisabledMonitors(mode, list))
                return false;
            if (onChanged)
                onChanged();
        }
    }
    return true;
}

} // namespace PhosphorPlacementSettings
