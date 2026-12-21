// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/EnginePlacementTransport.h>

#include "engineplacementtransport_internal.h"

#include <PhosphorEngineRuntime/AutotileService.h>
#include <PhosphorEngineRuntime/DmabufThumbnail.h>
#include <PhosphorEngineRuntime/DragResolver.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/ControlService.h>
#include <PhosphorEngineRuntime/OverlayControlService.h>
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/ScrollingService.h>
#include <PhosphorEngineRuntime/SettingsService.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>

#include <PhosphorProtocol/AutotileTypes.h>
#include <PhosphorProtocol/DragTypes.h>
#include <PhosphorProtocol/NavigationTypes.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorProtocol/WindowTypes.h>
#include <PhosphorProtocol/ZoneTypes.h>

#include <QByteArray>
#include <QStringList>
#include <QUuid>
#include <QVariantMap>

namespace PhosphorEngineRuntime {

using namespace EngineTransportDetail;
namespace Interface = PhosphorProtocol::Service::Interface;

PhosphorCompositor::TransportReply
EnginePlacementTransport::dispatchCall(const QString& interface, const QString& method, const QVariantList& args)
{
    if (isDetached()) {
        return makeUnavailable(QStringLiteral("EnginePlacementTransport is detached"));
    }

    if (interface == QLatin1String("org.freedesktop.DBus.Properties")) {
        if (method == QLatin1String("Get")) {
            QString targetInterface;
            QString property;
            if (!checkArity(args, 2) || !readArg(args, 0, targetInterface) || !readArg(args, 1, property)) {
                return makeInvalidArgs(interface, method);
            }
            return dispatchPropertyGet(targetInterface, property);
        }
        return makeUnknownMethod(interface, method);
    }

    if (interface == QLatin1String("org.freedesktop.DBus.Introspectable")) {
        if (method == QLatin1String("Introspect")) {
            if (!checkArity(args, 0)) {
                return makeInvalidArgs(interface, method);
            }
            return makeOk({QString()});
        }
        return makeUnknownMethod(interface, method);
    }

    if (interface == Interface::CompositorBridge) {
        return dispatchCompositorBridge(method, args);
    }
    if (interface == Interface::Screen) {
        return dispatchScreen(method, args);
    }
    if (interface == Interface::WindowTracking) {
        return dispatchWindowTracking(method, args);
    }
    if (interface == Interface::WindowDrag) {
        return dispatchWindowDrag(method, args);
    }
    if (interface == Interface::Snap) {
        return dispatchSnap(method, args);
    }
    if (interface == Interface::Tiling) {
        return dispatchTiling(method, args);
    }
    if (interface == Interface::Autotile) {
        return dispatchAutotile(method, args);
    }
    if (interface == Interface::Scrolling) {
        return dispatchScrolling(method, args);
    }
    if (interface == Interface::Settings) {
        return dispatchSettings(method, args);
    }
    if (interface == Interface::Rules) {
        return dispatchRules(method, args);
    }
    if (interface == Interface::Overlay) {
        return dispatchOverlay(method, args);
    }
    if (interface == Interface::LayoutRegistry) {
        return dispatchLayoutRegistry(method, args);
    }
    if (interface == Interface::Control) {
        return dispatchControl(method, args);
    }

    return makeUnknownMethod(interface, method);
}

PhosphorCompositor::TransportReply EnginePlacementTransport::dispatchWindowTracking(const QString& method,
                                                                                    const QVariantList& args)
{
    WindowTracker* tracker = m_runtime->windowTracker();
    if (!tracker) {
        return makeUnavailable(QStringLiteral("WindowTracker is not initialized"));
    }

    if (method == QLatin1String("setWindowMetadata")) {
        QString instanceId;
        QString appId;
        QString desktopFile;
        QString title;
        QString windowRole;
        int pid = 0;
        int virtualDesktop = 0;
        QString activity;
        int windowType = 0;
        QVariantMap extended;
        if (!checkArity(args, 10) || !readArg(args, 0, instanceId) || !readArg(args, 1, appId)
            || !readArg(args, 2, desktopFile) || !readArg(args, 3, title) || !readArg(args, 4, windowRole)
            || !readArg(args, 5, pid) || !readArg(args, 6, virtualDesktop) || !readArg(args, 7, activity)
            || !readArg(args, 8, windowType) || !readArg(args, 9, extended)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->setWindowMetadata(instanceId, appId, desktopFile, title, windowRole, pid, virtualDesktop, activity,
                                   windowType, extended);
        return makeOk();
    }
    if (method == QLatin1String("notifyDragOutUnsnap")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->notifyDragOutUnsnap(windowId);
        return makeOk();
    }
    if (method == QLatin1String("windowScreenChanged")) {
        QString windowId;
        QString newScreenId;
        if (!checkArity(args, 2) || !readArg(args, 0, windowId) || !readArg(args, 1, newScreenId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->windowScreenChanged(windowId, newScreenId);
        return makeOk();
    }
    if (method == QLatin1String("windowCrossedScreens")) {
        QString windowId;
        QString fromScreenId;
        QString toScreenId;
        if (!checkArity(args, 3) || !readArg(args, 0, windowId) || !readArg(args, 1, fromScreenId)
            || !readArg(args, 2, toScreenId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->windowCrossedScreens(windowId, fromScreenId, toScreenId);
        return makeOk();
    }
    if (method == QLatin1String("reportWindowScreenCrossing")) {
        QString windowId;
        QString fromScreenId;
        QString toScreenId;
        if (!checkArity(args, 3) || !readArg(args, 0, windowId) || !readArg(args, 1, fromScreenId)
            || !readArg(args, 2, toScreenId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->reportWindowScreenCrossing(windowId, fromScreenId, toScreenId);
        return makeOk();
    }
    if (method == QLatin1String("reportOutputSettle")) {
        PhosphorProtocol::OutputSettleRowList rows;
        if (!checkArity(args, 1) || !readArg(args, 0, rows)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({QVariant::fromValue(tracker->reportOutputSettle(rows))});
    }
    if (method == QLatin1String("setWindowSticky")) {
        QString windowId;
        bool sticky = false;
        if (!checkArity(args, 2) || !readArg(args, 0, windowId) || !readArg(args, 1, sticky)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->setWindowSticky(windowId, sticky);
        return makeOk();
    }
    if (method == QLatin1String("getPreFloatZone")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        QString zoneId;
        const bool found = tracker->getPreFloatZone(windowId, zoneId);
        return makeOk({found, zoneId});
    }
    if (method == QLatin1String("clearPreFloatZone")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->clearPreFloatZone(windowId);
        return makeOk();
    }
    if (method == QLatin1String("storePreTileGeometry")) {
        QString windowId;
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        QString screenId;
        bool overwrite = false;
        if (!checkArity(args, 7) || !readArg(args, 0, windowId) || !readArg(args, 1, x) || !readArg(args, 2, y)
            || !readArg(args, 3, width) || !readArg(args, 4, height) || !readArg(args, 5, screenId)
            || !readArg(args, 6, overwrite)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->storePreTileGeometry(windowId, x, y, width, height, screenId, overwrite);
        return makeOk();
    }
    if (method == QLatin1String("hasPreTileGeometry")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({tracker->hasPreTileGeometry(windowId)});
    }
    if (method == QLatin1String("clearPreTileGeometry")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->clearPreTileGeometry(windowId);
        return makeOk();
    }
    if (method == QLatin1String("getPreTileGeometries")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({QVariant::fromValue(tracker->getPreTileGeometries())});
    }
    if (method == QLatin1String("windowClosed")) {
        QString windowId;
        QString screenId;
        if (!checkArity(args, 2) || !readArg(args, 0, windowId) || !readArg(args, 1, screenId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->windowClosed(windowId, screenId);
        return makeOk();
    }
    if (method == QLatin1String("windowActivated")) {
        QString windowId;
        QString screenId;
        if (!checkArity(args, 2) || !readArg(args, 0, windowId) || !readArg(args, 1, screenId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->windowActivated(windowId, screenId);
        return makeOk();
    }
    if (method == QLatin1String("setFrameGeometry")) {
        QString windowId;
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        if (!checkArity(args, 5) || !readArg(args, 0, windowId) || !readArg(args, 1, x) || !readArg(args, 2, y)
            || !readArg(args, 3, width) || !readArg(args, 4, height)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->setFrameGeometry(windowId, x, y, width, height);
        return makeOk();
    }
    if (method == QLatin1String("notifyWindowResized")) {
        QString windowId;
        int oldX = 0;
        int oldY = 0;
        int oldW = 0;
        int oldH = 0;
        int newX = 0;
        int newY = 0;
        int newW = 0;
        int newH = 0;
        if (!checkArity(args, 9) || !readArg(args, 0, windowId) || !readArg(args, 1, oldX) || !readArg(args, 2, oldY)
            || !readArg(args, 3, oldW) || !readArg(args, 4, oldH) || !readArg(args, 5, newX) || !readArg(args, 6, newY)
            || !readArg(args, 7, newW) || !readArg(args, 8, newH)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->notifyWindowResized(windowId, oldX, oldY, oldW, oldH, newX, newY, newW, newH);
        return makeOk();
    }
    if (method == QLatin1String("cursorScreenChanged")) {
        QString screenId;
        if (!checkArity(args, 1) || !readArg(args, 0, screenId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->cursorScreenChanged(screenId);
        return makeOk();
    }
    if (method == QLatin1String("activeWindowScreenChanged")) {
        QString windowId;
        QString screenId;
        if (!checkArity(args, 2) || !readArg(args, 0, windowId) || !readArg(args, 1, screenId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->activeWindowScreenChanged(windowId, screenId);
        return makeOk();
    }
    if (method == QLatin1String("screenDesktopChanged")) {
        QString screenId;
        int desktop = 0;
        if (!checkArity(args, 2) || !readArg(args, 0, screenId) || !readArg(args, 1, desktop)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->screenDesktopChanged(screenId, desktop);
        return makeOk();
    }
    if (method == QLatin1String("seedScreenDesktop")) {
        QString screenId;
        int desktop = 0;
        if (!checkArity(args, 2) || !readArg(args, 0, screenId) || !readArg(args, 1, desktop)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->seedScreenDesktop(screenId, desktop);
        return makeOk();
    }
    if (method == QLatin1String("reportPerOutputDesktopsMode")) {
        bool enabled = false;
        if (!checkArity(args, 1) || !readArg(args, 0, enabled)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->reportPerOutputDesktopsMode(enabled);
        return makeOk();
    }
    if (method == QLatin1String("reportNavigationFeedback")) {
        bool success = false;
        QString action;
        QString reason;
        QString sourceZoneId;
        QString targetZoneId;
        QString screenId;
        if (!checkArity(args, 6) || !readArg(args, 0, success) || !readArg(args, 1, action) || !readArg(args, 2, reason)
            || !readArg(args, 3, sourceZoneId) || !readArg(args, 4, targetZoneId) || !readArg(args, 5, screenId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->reportNavigationFeedback(success, action, reason, sourceZoneId, targetZoneId, screenId);
        return makeOk();
    }
    if (method == QLatin1String("getValidatedPreTileGeometry")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        const bool ok = tracker->getValidatedPreTileGeometry(windowId, x, y, width, height);
        return makeOk({ok, x, y, width, height});
    }
    if (method == QLatin1String("getValidatedPreTileGeometryForScreen")) {
        QString windowId;
        QString screenId;
        if (!checkArity(args, 2) || !readArg(args, 0, windowId) || !readArg(args, 1, screenId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        const bool ok = tracker->getValidatedPreTileGeometryForScreen(windowId, screenId, x, y, width, height);
        return makeOk({ok, x, y, width, height});
    }
    if (method == QLatin1String("getZoneForWindow")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({tracker->getZoneForWindow(windowId)});
    }
    if (method == QLatin1String("getMultiZoneForWindow")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({tracker->getMultiZoneForWindow(windowId)});
    }
    if (method == QLatin1String("getWindowsInZone")) {
        QString zoneId;
        if (!checkArity(args, 1) || !readArg(args, 0, zoneId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({tracker->getWindowsInZone(zoneId)});
    }
    if (method == QLatin1String("getSnappedWindows")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({tracker->getSnappedWindows()});
    }
    if (method == QLatin1String("pruneStaleWindows")) {
        QStringList aliveWindowIds;
        if (!checkArity(args, 1) || !readArg(args, 0, aliveWindowIds)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->pruneStaleWindows(aliveWindowIds);
        return makeOk();
    }
    if (method == QLatin1String("reapplyWindowAppearance")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->reapplyWindowAppearance();
        return makeOk();
    }
    if (method == QLatin1String("getEmptyZones")) {
        QString screenId;
        if (!checkArity(args, 1) || !readArg(args, 0, screenId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({QVariant::fromValue(tracker->getEmptyZones(screenId))});
    }
    if (method == QLatin1String("getSnapAssistCandidates")) {
        if (!checkArityRange(args, 1, 3)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        QString screenId;
        QString excludeWindowId;
        QString requireSnappedWindowId;
        if (!readArg(args, 0, screenId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        if (args.size() >= 2 && !readArg(args, 1, excludeWindowId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        if (args.size() >= 3 && !readArg(args, 2, requireSnappedWindowId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk(
            {QVariant::fromValue(tracker->getSnapAssistCandidates(screenId, excludeWindowId, requireSnappedWindowId))});
    }
    if (method == QLatin1String("isWindowExcluded")) {
        if (!checkArityRange(args, 1, 2)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        QString windowId;
        QString screenId;
        if (!readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        if (args.size() >= 2 && !readArg(args, 1, screenId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({tracker->isWindowExcluded(windowId, screenId)});
    }
    if (method == QLatin1String("isWindowEligibleForTiling")) {
        if (!checkArityRange(args, 1, 2)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        QString windowId;
        QString screenId;
        if (!readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        if (args.size() >= 2 && !readArg(args, 1, screenId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({tracker->isWindowEligibleForTiling(windowId, screenId)});
    }
    if (method == QLatin1String("getLastUsedZoneId")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({tracker->getLastUsedZoneId()});
    }
    if (method == QLatin1String("getUpdatedWindowGeometries")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({QVariant::fromValue(tracker->getUpdatedWindowGeometries())});
    }
    if (method == QLatin1String("getPendingRestoreGeometries")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({tracker->getPendingRestoreGeometries()});
    }
    if (method == QLatin1String("getWindowState")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({QVariant::fromValue(tracker->getWindowState(windowId))});
    }
    if (method == QLatin1String("getAllWindowStates")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({QVariant::fromValue(tracker->getAllWindowStates())});
    }
    if (method == QLatin1String("activateWindow")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->activateWindow(windowId);
        return makeOk();
    }
    if (method == QLatin1String("getWindowMetadata")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        QString title;
        QString desktopFile;
        const QString appId = tracker->getWindowMetadata(windowId, title, desktopFile);
        return makeOk({appId, title, desktopFile});
    }
    if (method == QLatin1String("moveWindowToDesktop")) {
        QString windowId;
        int desktop = 0;
        if (!checkArity(args, 2) || !readArg(args, 0, windowId) || !readArg(args, 1, desktop)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->moveWindowToDesktop(windowId, desktop);
        return makeOk();
    }
    if (method == QLatin1String("getUrgentWindows")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({tracker->getUrgentWindows()});
    }
    if (method == QLatin1String("getWindowStatesForDesktop")) {
        QString screenId;
        int virtualDesktop = 0;
        if (!checkArity(args, 2) || !readArg(args, 0, screenId) || !readArg(args, 1, virtualDesktop)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({QVariant::fromValue(tracker->getWindowStatesForDesktop(screenId, virtualDesktop))});
    }
    if (method == QLatin1String("findWindowByPid")) {
        int pid = 0;
        if (!checkArity(args, 1) || !readArg(args, 0, pid)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({tracker->findWindowByPid(pid)});
    }
    if (method == QLatin1String("isWindowFloating")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({tracker->isWindowFloating(windowId)});
    }
    if (method == QLatin1String("queryWindowFloating")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({tracker->queryWindowFloating(windowId)});
    }
    if (method == QLatin1String("setWindowFloating")) {
        QString windowId;
        bool floating = false;
        if (!checkArity(args, 2) || !readArg(args, 0, windowId) || !readArg(args, 1, floating)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->setWindowFloating(windowId, floating);
        return makeOk();
    }
    if (method == QLatin1String("getFloatingWindows")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({tracker->getFloatingWindows()});
    }
    if (method == QLatin1String("getZoneGeometry")) {
        QString zoneId;
        if (!checkArity(args, 1) || !readArg(args, 0, zoneId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({QVariant::fromValue(tracker->getZoneGeometry(zoneId))});
    }
    if (method == QLatin1String("getZoneGeometryForScreen")) {
        QString zoneId;
        QString screenId;
        if (!checkArity(args, 2) || !readArg(args, 0, zoneId) || !readArg(args, 1, screenId)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({QVariant::fromValue(tracker->getZoneGeometryForScreen(zoneId, screenId))});
    }
    if (method == QLatin1String("setWindowFloatingForScreen")) {
        QString windowId;
        QString screenId;
        bool floating = false;
        if (!checkArity(args, 3) || !readArg(args, 0, windowId) || !readArg(args, 1, screenId)
            || !readArg(args, 2, floating)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->setWindowFloatingForScreen(windowId, screenId, floating);
        return makeOk();
    }
    if (method == QLatin1String("setMinimizeFloatPolicy")) {
        bool enabled = false;
        int minimizeDebounceMs = 50;
        int unminimizeGraceMs = 0;
        if (!checkArityRange(args, 1, 3) || !readArg(args, 0, enabled)
            || (args.size() > 1 && !readArg(args, 1, minimizeDebounceMs))
            || (args.size() > 2 && !readArg(args, 2, unminimizeGraceMs))) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        tracker->setMinimizeFloatPolicy(enabled, minimizeDebounceMs, unminimizeGraceMs);
        return makeOk();
    }
    if (method == QLatin1String("minimizeFloatPolicyEnabled")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::WindowTracking), method);
        }
        return makeOk({tracker->minimizeFloatPolicyEnabled()});
    }

    return makeUnknownMethod(QString(Interface::WindowTracking), method);
}

PhosphorCompositor::TransportReply EnginePlacementTransport::dispatchWindowDrag(const QString& method,
                                                                                const QVariantList& args)
{
    DragResolver* resolver = m_runtime->dragResolver();
    if (!resolver) {
        return makeUnavailable(QStringLiteral("DragResolver is not initialized"));
    }

    if (method == QLatin1String("beginDrag")) {
        QString windowId;
        int frameX = 0;
        int frameY = 0;
        int frameWidth = 0;
        int frameHeight = 0;
        QString startScreenId;
        int mouseButtons = 0;
        if (!checkArity(args, 7) || !readArg(args, 0, windowId) || !readArg(args, 1, frameX)
            || !readArg(args, 2, frameY) || !readArg(args, 3, frameWidth) || !readArg(args, 4, frameHeight)
            || !readArg(args, 5, startScreenId) || !readArg(args, 6, mouseButtons)) {
            return makeInvalidArgs(QString(Interface::WindowDrag), method);
        }
        const PhosphorProtocol::DragPolicy policy =
            resolver->beginDrag(windowId, frameX, frameY, frameWidth, frameHeight, startScreenId, mouseButtons);
        return makeOk({QVariant::fromValue(policy)});
    }
    if (method == QLatin1String("endDrag")) {
        QString windowId;
        int cursorX = 0;
        int cursorY = 0;
        int modifiers = 0;
        int mouseButtons = 0;
        bool cancelled = false;
        if (!checkArity(args, 6) || !readArg(args, 0, windowId) || !readArg(args, 1, cursorX)
            || !readArg(args, 2, cursorY) || !readArg(args, 3, modifiers) || !readArg(args, 4, mouseButtons)
            || !readArg(args, 5, cancelled)) {
            return makeInvalidArgs(QString(Interface::WindowDrag), method);
        }
        const PhosphorProtocol::DragOutcome outcome =
            resolver->endDrag(windowId, cursorX, cursorY, modifiers, mouseButtons, cancelled);
        return makeOk({QVariant::fromValue(outcome)});
    }
    if (method == QLatin1String("updateDragCursor")) {
        QString windowId;
        int cursorX = 0;
        int cursorY = 0;
        int modifiers = 0;
        int mouseButtons = 0;
        if (!checkArity(args, 5) || !readArg(args, 0, windowId) || !readArg(args, 1, cursorX)
            || !readArg(args, 2, cursorY) || !readArg(args, 3, modifiers) || !readArg(args, 4, mouseButtons)) {
            return makeInvalidArgs(QString(Interface::WindowDrag), method);
        }
        resolver->updateDragCursor(windowId, cursorX, cursorY, modifiers, mouseButtons);
        return makeOk();
    }
    if (method == QLatin1String("registerDropProxy")) {
        QString screenId;
        QString proxyJson;
        if (!checkArity(args, 2) || !readArg(args, 0, screenId) || !readArg(args, 1, proxyJson)) {
            return makeInvalidArgs(QString(Interface::WindowDrag), method);
        }
        (void)resolver->registerDropProxy(screenId, proxyJson);
        return makeOk();
    }
    if (method == QLatin1String("unregisterDropProxy")) {
        QString screenId;
        if (!checkArity(args, 1) || !readArg(args, 0, screenId)) {
            return makeInvalidArgs(QString(Interface::WindowDrag), method);
        }
        (void)resolver->unregisterDropProxy(screenId);
        return makeOk();
    }
    if (method == QLatin1String("selectorScrollWheel")) {
        int angleDeltaY = 0;
        if (!checkArity(args, 1) || !readArg(args, 0, angleDeltaY)) {
            return makeInvalidArgs(QString(Interface::WindowDrag), method);
        }
        resolver->selectorScrollWheel(angleDeltaY);
        return makeOk();
    }
    if (method == QLatin1String("cancelSnap")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::WindowDrag), method);
        }
        resolver->cancelSnap();
        return makeOk();
    }
    if (method == QLatin1String("clearForCompositorReconnect")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::WindowDrag), method);
        }
        resolver->clearForCompositorReconnect();
        return makeOk();
    }

    return makeUnknownMethod(QString(Interface::WindowDrag), method);
}

PhosphorCompositor::TransportReply EnginePlacementTransport::dispatchSnap(const QString& method,
                                                                          const QVariantList& args)
{
    SnapService* svc = m_runtime->snapService();
    if (!svc) {
        return makeUnavailable(QStringLiteral("SnapService is not initialized"));
    }

    if (method == QLatin1String("windowSnapped")) {
        QString windowId;
        QString zoneId;
        QString screenId;
        if (!checkArity(args, 3) || !readArg(args, 0, windowId) || !readArg(args, 1, zoneId)
            || !readArg(args, 2, screenId)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->windowSnapped(windowId, zoneId, screenId);
        return makeOk();
    }
    if (method == QLatin1String("windowSnappedMultiZone")) {
        QString windowId;
        QStringList zoneIds;
        QString screenId;
        if (!checkArity(args, 3) || !readArg(args, 0, windowId) || !readArg(args, 1, zoneIds)
            || !readArg(args, 2, screenId)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->windowSnappedMultiZone(windowId, zoneIds, screenId);
        return makeOk();
    }
    if (method == QLatin1String("windowUnsnapped")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->windowUnsnapped(windowId);
        return makeOk();
    }
    if (method == QLatin1String("windowsSnappedBatch")) {
        PhosphorProtocol::SnapConfirmationList entries;
        if (!checkArity(args, 1) || !readArg(args, 0, entries)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->windowsSnappedBatch(entries);
        return makeOk();
    }
    if (method == QLatin1String("recordSnapIntent")) {
        QString windowId;
        bool wasUserInitiated = false;
        if (!checkArity(args, 2) || !readArg(args, 0, windowId) || !readArg(args, 1, wasUserInitiated)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->recordSnapIntent(windowId, wasUserInitiated);
        return makeOk();
    }
    if (method == QLatin1String("snapToLastZone") || method == QLatin1String("snapToAppRule")
        || method == QLatin1String("snapToEmptyZone")) {
        QString windowId;
        QString screenId;
        bool sticky = false;
        if (!checkArity(args, 3) || !readArg(args, 0, windowId) || !readArg(args, 1, screenId)
            || !readArg(args, 2, sticky)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        int snapX = 0;
        int snapY = 0;
        int snapW = 0;
        int snapH = 0;
        bool shouldSnap = false;
        if (method == QLatin1String("snapToLastZone")) {
            svc->snapToLastZone(windowId, screenId, sticky, snapX, snapY, snapW, snapH, shouldSnap);
        } else if (method == QLatin1String("snapToAppRule")) {
            svc->snapToAppRule(windowId, screenId, sticky, snapX, snapY, snapW, snapH, shouldSnap);
        } else {
            svc->snapToEmptyZone(windowId, screenId, sticky, snapX, snapY, snapW, snapH, shouldSnap);
        }
        return makeOk({snapX, snapY, snapW, snapH, shouldSnap});
    }
    if (method == QLatin1String("resolveWindowRestore")) {
        QString windowId;
        QString screenId;
        bool sticky = false;
        int restoreReason = 0;
        if (!checkArity(args, 4) || !readArg(args, 0, windowId) || !readArg(args, 1, screenId)
            || !readArg(args, 2, sticky) || !readArg(args, 3, restoreReason)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        int snapX = 0;
        int snapY = 0;
        int snapW = 0;
        int snapH = 0;
        bool shouldSnap = false;
        svc->resolveWindowRestore(windowId, screenId, sticky, restoreReason, snapX, snapY, snapW, snapH, shouldSnap);
        return makeOk({snapX, snapY, snapW, snapH, shouldSnap});
    }
    if (method == QLatin1String("resnapToNewLayout")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->resnapToNewLayout();
        return makeOk();
    }
    if (method == QLatin1String("resnapCurrentAssignments")) {
        QString screenFilter;
        if (!checkArityRange(args, 0, 1) || (!args.isEmpty() && !readArg(args, 0, screenFilter))) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->resnapCurrentAssignments(screenFilter);
        return makeOk();
    }
    if (method == QLatin1String("resnapFromAutotileOrder")) {
        QStringList windowOrder;
        QString screenId;
        if (!checkArity(args, 2) || !readArg(args, 0, windowOrder) || !readArg(args, 1, screenId)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->resnapFromAutotileOrder(windowOrder, screenId);
        return makeOk();
    }
    if (method == QLatin1String("calculateSnapAllWindows")) {
        QStringList windowIds;
        QString screenId;
        if (!checkArity(args, 2) || !readArg(args, 0, windowIds) || !readArg(args, 1, screenId)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        return makeOk({QVariant::fromValue(svc->calculateSnapAllWindows(windowIds, screenId))});
    }
    if (method == QLatin1String("snapAllWindows")) {
        QString screenId;
        if (!checkArity(args, 1) || !readArg(args, 0, screenId)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->snapAllWindows(screenId);
        return makeOk();
    }
    if (method == QLatin1String("handleBatchedResnap")) {
        QString resnapData;
        if (!checkArity(args, 1) || !readArg(args, 0, resnapData)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->handleBatchedResnap(resnapData, true);
        return makeOk();
    }
    if (method == QLatin1String("moveWindowToAdjacentZone")) {
        QString direction;
        if (!checkArity(args, 1) || !readArg(args, 0, direction)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->moveWindowToAdjacentZone(direction);
        return makeOk();
    }
    if (method == QLatin1String("focusAdjacentZone")) {
        QString direction;
        if (!checkArity(args, 1) || !readArg(args, 0, direction)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->focusAdjacentZone(direction);
        return makeOk();
    }
    if (method == QLatin1String("pushToEmptyZone")) {
        QString screenId;
        if (!checkArityRange(args, 0, 1) || (!args.isEmpty() && !readArg(args, 0, screenId))) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->pushToEmptyZone(screenId);
        return makeOk();
    }
    if (method == QLatin1String("restoreWindowSize")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->restoreWindowSize();
        return makeOk();
    }
    if (method == QLatin1String("swapWindowWithAdjacentZone")) {
        QString direction;
        if (!checkArity(args, 1) || !readArg(args, 0, direction)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->swapWindowWithAdjacentZone(direction);
        return makeOk();
    }
    if (method == QLatin1String("snapToZoneByNumber")) {
        int zoneNumber = 0;
        QString screenId;
        if (!checkArityRange(args, 1, 2) || !readArg(args, 0, zoneNumber)
            || (args.size() > 1 && !readArg(args, 1, screenId))) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->snapToZoneByNumber(zoneNumber, screenId);
        return makeOk();
    }
    if (method == QLatin1String("rotateWindowsInLayout")) {
        bool clockwise = false;
        QString screenId;
        if (!checkArityRange(args, 1, 2) || !readArg(args, 0, clockwise)
            || (args.size() > 1 && !readArg(args, 1, screenId))) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->rotateWindowsInLayout(clockwise, screenId);
        return makeOk();
    }
    if (method == QLatin1String("cycleWindowsInZone")) {
        bool forward = false;
        if (!checkArity(args, 1) || !readArg(args, 0, forward)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->cycleWindowsInZone(forward);
        return makeOk();
    }
    if (method == QLatin1String("moveWindowToZone")) {
        QString windowId;
        QString zoneId;
        if (!checkArity(args, 2) || !readArg(args, 0, windowId) || !readArg(args, 1, zoneId)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->moveWindowToZone(windowId, zoneId);
        return makeOk();
    }
    if (method == QLatin1String("swapWindowsById")) {
        QString windowId1;
        QString windowId2;
        if (!checkArity(args, 2) || !readArg(args, 0, windowId1) || !readArg(args, 1, windowId2)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->swapWindowsById(windowId1, windowId2);
        return makeOk();
    }
    if (method == QLatin1String("toggleFloatForWindow")) {
        QString windowId;
        QString screenId;
        if (!checkArity(args, 2) || !readArg(args, 0, windowId) || !readArg(args, 1, screenId)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->toggleFloatForWindow(windowId, screenId);
        return makeOk();
    }
    if (method == QLatin1String("setWindowFloat")) {
        QString windowId;
        bool floating = false;
        if (!checkArity(args, 2) || !readArg(args, 0, windowId) || !readArg(args, 1, floating)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->setWindowFloat(windowId, floating);
        return makeOk();
    }
    if (method == QLatin1String("calculateUnfloatRestore")) {
        QString windowId;
        QString screenId;
        if (!checkArity(args, 2) || !readArg(args, 0, windowId) || !readArg(args, 1, screenId)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        return makeOk({QVariant::fromValue(svc->calculateUnfloatRestore(windowId, screenId))});
    }
    if (method == QLatin1String("windowUnsnappedForFloat")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->windowUnsnappedForFloat(windowId);
        return makeOk();
    }
    if (method == QLatin1String("windowResizedItselfInZone")) {
        QString windowId;
        int width = 0;
        int height = 0;
        if (!checkArity(args, 3) || !readArg(args, 0, windowId) || !readArg(args, 1, width)
            || !readArg(args, 2, height)) {
            return makeInvalidArgs(QString(Interface::Snap), method);
        }
        svc->windowResizedItselfInZone(windowId, width, height);
        return makeOk();
    }

    return makeUnknownMethod(QString(Interface::Snap), method);
}

PhosphorCompositor::TransportReply EnginePlacementTransport::dispatchTiling(const QString& method,
                                                                            const QVariantList& args)
{
    TilingService* svc = m_runtime->tilingService();
    if (!svc) {
        return makeUnavailable(QStringLiteral("TilingService is not initialized"));
    }

    if (method == QLatin1String("retile")) {
        QString screenId;
        if (!checkArity(args, 1) || !readArg(args, 0, screenId)) {
            return makeInvalidArgs(QString(Interface::Tiling), method);
        }
        svc->retile(screenId);
        return makeOk();
    }
    if (method == QLatin1String("retileAllScreens")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Tiling), method);
        }
        svc->retileAllScreens();
        return makeOk();
    }
    if (method == QLatin1String("windowOpened")) {
        QString windowId;
        QString screenId;
        int minW = 0;
        int minH = 0;
        if (!checkArity(args, 4) || !readArg(args, 0, windowId) || !readArg(args, 1, screenId)
            || !readArg(args, 2, minW) || !readArg(args, 3, minH)) {
            return makeInvalidArgs(QString(Interface::Tiling), method);
        }
        svc->windowOpened(windowId, screenId, minW, minH);
        return makeOk();
    }
    if (method == QLatin1String("windowReannounced")) {
        QString windowId;
        QString screenId;
        int minW = 0;
        int minH = 0;
        if (!checkArity(args, 4) || !readArg(args, 0, windowId) || !readArg(args, 1, screenId)
            || !readArg(args, 2, minW) || !readArg(args, 3, minH)) {
            return makeInvalidArgs(QString(Interface::Tiling), method);
        }
        svc->windowReannounced(windowId, screenId, minW, minH);
        return makeOk();
    }
    if (method == QLatin1String("windowsOpenedBatch")) {
        PhosphorProtocol::WindowOpenedList entries;
        if (!checkArity(args, 1) || !readArg(args, 0, entries)) {
            return makeInvalidArgs(QString(Interface::Tiling), method);
        }
        svc->windowsOpenedBatch(entries);
        return makeOk();
    }
    if (method == QLatin1String("windowMinSizeUpdated")) {
        QString windowId;
        int minW = 0;
        int minH = 0;
        if (!checkArity(args, 3) || !readArg(args, 0, windowId) || !readArg(args, 1, minW) || !readArg(args, 2, minH)) {
            return makeInvalidArgs(QString(Interface::Tiling), method);
        }
        svc->windowMinSizeUpdated(windowId, minW, minH);
        return makeOk();
    }
    if (method == QLatin1String("windowClosed")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::Tiling), method);
        }
        svc->windowClosed(windowId);
        return makeOk();
    }
    if (method == QLatin1String("releaseWindowTracking")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::Tiling), method);
        }
        svc->releaseWindowTracking(windowId);
        return makeOk();
    }
    if (method == QLatin1String("notifyWindowFocused")) {
        QString windowId;
        QString screenId;
        if (!checkArity(args, 2) || !readArg(args, 0, windowId) || !readArg(args, 1, screenId)) {
            return makeInvalidArgs(QString(Interface::Tiling), method);
        }
        svc->notifyWindowFocused(windowId, screenId);
        return makeOk();
    }
    if (method == QLatin1String("scrollTabStrips")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Tiling), method);
        }
        return makeOk({svc->scrollTabStrips()});
    }
    if (method == QLatin1String("scrollTabPaintOverrides")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Tiling), method);
        }
        return makeOk({svc->scrollTabPaintOverrides()});
    }
    if (method == QLatin1String("scrollTabColors")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::Tiling), method);
        }
        return makeOk({svc->scrollTabColors(windowId)});
    }
    if (method == QLatin1String("currentTilesJson")) {
        QString screenId;
        if (!checkArity(args, 1) || !readArg(args, 0, screenId)) {
            return makeInvalidArgs(QString(Interface::Tiling), method);
        }
        return makeOk({svc->currentTilesJson(screenId)});
    }
    if (method == QLatin1String("managedFocusedWindow")) {
        QString screenId;
        if (!checkArity(args, 1) || !readArg(args, 0, screenId)) {
            return makeInvalidArgs(QString(Interface::Tiling), method);
        }
        return makeOk({svc->managedFocusedWindow(screenId)});
    }
    if (method == QLatin1String("applyWindowContextEdit")) {
        QString windowId;
        QString screenId;
        QVariantList previousDesktops;
        QVariantList currentDesktops;
        QStringList previousActivities;
        QStringList currentActivities;
        bool isActivityAxis = false;
        if (!checkArityRange(args, 6, 7) || !readArg(args, 0, windowId) || !readArg(args, 1, screenId)
            || !readArg(args, 2, previousDesktops) || !readArg(args, 3, currentDesktops)
            || !readArg(args, 4, previousActivities) || !readArg(args, 5, currentActivities)
            || (args.size() > 6 && !readArg(args, 6, isActivityAxis))) {
            return makeInvalidArgs(QString(Interface::Tiling), method);
        }
        return makeOk({svc->applyWindowContextEdit(windowId, screenId, previousDesktops, currentDesktops,
                                                   previousActivities, currentActivities, isActivityAxis)});
    }
    if (method == QLatin1String("applyDesktopSwitch")) {
        QStringList removedScreens;
        if (!checkArity(args, 1) || !readArg(args, 0, removedScreens)) {
            return makeInvalidArgs(QString(Interface::Tiling), method);
        }
        return makeOk({svc->applyDesktopSwitch(removedScreens)});
    }

    return makeUnknownMethod(QString(Interface::Tiling), method);
}

PhosphorCompositor::TransportReply EnginePlacementTransport::dispatchAutotile(const QString& method,
                                                                              const QVariantList& args)
{
    AutotileService* svc = m_runtime->autotileService();
    if (!svc) {
        return makeUnavailable(QStringLiteral("AutotileService is not initialized"));
    }

    if (method == QLatin1String("toggleMaximizeToEdges")) {
        QString screenId;
        QString windowId;
        if (!checkArity(args, 2) || !readArg(args, 0, screenId) || !readArg(args, 1, windowId)) {
            return makeInvalidArgs(QString(Interface::Autotile), method);
        }
        return makeOk({svc->toggleMaximizeToEdges(screenId, windowId)});
    }
    if (method == QLatin1String("swapWindows")) {
        QString id1;
        QString id2;
        if (!checkArity(args, 2) || !readArg(args, 0, id1) || !readArg(args, 1, id2)) {
            return makeInvalidArgs(QString(Interface::Autotile), method);
        }
        svc->swapWindows(id1, id2);
        return makeOk();
    }
    if (method == QLatin1String("promoteToMaster")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::Autotile), method);
        }
        svc->promoteToMaster(windowId);
        return makeOk();
    }
    if (method == QLatin1String("demoteFromMaster")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::Autotile), method);
        }
        svc->demoteFromMaster(windowId);
        return makeOk();
    }
    if (method == QLatin1String("focusMaster")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Autotile), method);
        }
        svc->focusMaster();
        return makeOk();
    }
    if (method == QLatin1String("focusNext")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Autotile), method);
        }
        svc->focusNext();
        return makeOk();
    }
    if (method == QLatin1String("focusPrevious")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Autotile), method);
        }
        svc->focusPrevious();
        return makeOk();
    }
    if (method == QLatin1String("availableAlgorithms")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Autotile), method);
        }
        return makeOk({svc->availableAlgorithms()});
    }
    if (method == QLatin1String("algorithmInfo")) {
        QString algorithmId;
        if (!checkArity(args, 1) || !readArg(args, 0, algorithmId)) {
            return makeInvalidArgs(QString(Interface::Autotile), method);
        }
        return makeOk({QVariant::fromValue(svc->algorithmInfo(algorithmId))});
    }

    return makeUnknownMethod(QString(Interface::Autotile), method);
}

PhosphorCompositor::TransportReply EnginePlacementTransport::dispatchScrolling(const QString& method,
                                                                               const QVariantList& args)
{
    ScrollingService* svc = m_runtime->scrollingService();
    if (!svc) {
        return makeUnavailable(QStringLiteral("ScrollingService is not initialized"));
    }

    if (method == QLatin1String("centeredResizeSpan")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::Scrolling), method);
        }
        return makeOk({svc->centeredResizeSpan(windowId)});
    }
    if (method == QLatin1String("clearWindowedFullscreen")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::Scrolling), method);
        }
        svc->clearWindowedFullscreen(windowId);
        return makeOk();
    }
    if (method == QLatin1String("reapplyWindowGeometry")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::Scrolling), method);
        }
        svc->reapplyWindowGeometry(windowId);
        return makeOk();
    }
    if (method == QLatin1String("reportCommittedSize")) {
        QString windowId;
        int offeredW = 0;
        int offeredH = 0;
        int committedW = 0;
        int committedH = 0;
        if (!checkArity(args, 5) || !readArg(args, 0, windowId) || !readArg(args, 1, offeredW)
            || !readArg(args, 2, offeredH) || !readArg(args, 3, committedW) || !readArg(args, 4, committedH)) {
            return makeInvalidArgs(QString(Interface::Scrolling), method);
        }
        svc->reportCommittedSize(windowId, offeredW, offeredH, committedW, committedH);
        return makeOk();
    }
    if (method == QLatin1String("setWindowFullscreenFloat")) {
        QString windowId;
        QString screenId;
        bool floating = false;
        if (!checkArity(args, 3) || !readArg(args, 0, windowId) || !readArg(args, 1, screenId)
            || !readArg(args, 2, floating)) {
            return makeInvalidArgs(QString(Interface::Scrolling), method);
        }
        return makeOk({svc->setWindowFullscreenFloat(windowId, screenId, floating)});
    }
    if (method == QLatin1String("focusColumn")) {
        QString screenId;
        int delta = 0;
        if (!checkArity(args, 2) || !readArg(args, 0, screenId) || !readArg(args, 1, delta)) {
            return makeInvalidArgs(QString(Interface::Scrolling), method);
        }
        svc->focusColumn(screenId, delta);
        return makeOk();
    }
    if (method == QLatin1String("scrollView")) {
        QString screenId;
        int delta = 0;
        if (!checkArity(args, 2) || !readArg(args, 0, screenId) || !readArg(args, 1, delta)) {
            return makeInvalidArgs(QString(Interface::Scrolling), method);
        }
        svc->scrollView(screenId, delta);
        return makeOk();
    }
    if (method == QLatin1String("focusColumnAt")) {
        QString screenId;
        int index = 0;
        if (!checkArity(args, 2) || !readArg(args, 0, screenId) || !readArg(args, 1, index)) {
            return makeInvalidArgs(QString(Interface::Scrolling), method);
        }
        svc->focusColumnAt(screenId, index);
        return makeOk();
    }
    if (method == QLatin1String("moveColumnTo")) {
        QString screenId;
        int from = 0;
        int to = 0;
        if (!checkArity(args, 3) || !readArg(args, 0, screenId) || !readArg(args, 1, from) || !readArg(args, 2, to)) {
            return makeInvalidArgs(QString(Interface::Scrolling), method);
        }
        svc->moveColumnTo(screenId, from, to);
        return makeOk();
    }
    if (method == QLatin1String("moveWindowToColumnAsTab")) {
        QString screenId;
        QString windowId;
        int targetColumn = -1;
        if (!checkArity(args, 3) || !readArg(args, 0, screenId) || !readArg(args, 1, windowId)
            || !readArg(args, 2, targetColumn)) {
            return makeInvalidArgs(QString(Interface::Scrolling), method);
        }
        return makeOk({svc->moveWindowToColumnAsTab(screenId, windowId, targetColumn)});
    }
    if (method == QLatin1String("scrollViewByPx")) {
        QString screenId;
        int px = 0;
        if (!checkArity(args, 2) || !readArg(args, 0, screenId) || !readArg(args, 1, px)) {
            return makeInvalidArgs(QString(Interface::Scrolling), method);
        }
        svc->scrollViewByPx(screenId, px);
        return makeOk();
    }
    if (method == QLatin1String("commitScrollPan")) {
        QString screenId;
        double deltaPx = 0.0;
        double velocityPxPerSec = 0.0;
        if (!checkArity(args, 3) || !readArg(args, 0, screenId) || !readArg(args, 1, deltaPx)
            || !readArg(args, 2, velocityPxPerSec)) {
            return makeInvalidArgs(QString(Interface::Scrolling), method);
        }
        svc->commitScrollPan(screenId, deltaPx, velocityPxPerSec);
        return makeOk();
    }
    if (method == QLatin1String("toggleMaximizeColumn")) {
        QString screenId;
        QString windowId;
        if (!checkArity(args, 2) || !readArg(args, 0, screenId) || !readArg(args, 1, windowId)) {
            return makeInvalidArgs(QString(Interface::Scrolling), method);
        }
        return makeOk({svc->toggleMaximizeColumn(screenId, windowId)});
    }
    if (method == QLatin1String("toggleMaximizeToEdges")) {
        QString screenId;
        QString windowId;
        if (!checkArity(args, 2) || !readArg(args, 0, screenId) || !readArg(args, 1, windowId)) {
            return makeInvalidArgs(QString(Interface::Scrolling), method);
        }
        return makeOk({svc->toggleMaximizeToEdges(screenId, windowId)});
    }
    if (method == QLatin1String("linkColumn")) {
        QString windowId;
        int delta = 0;
        if (!checkArity(args, 2) || !readArg(args, 0, windowId) || !readArg(args, 1, delta)) {
            return makeInvalidArgs(QString(Interface::Scrolling), method);
        }
        return makeOk({svc->linkColumn(windowId, delta)});
    }
    if (method == QLatin1String("unlinkColumn")) {
        QString windowId;
        if (!checkArity(args, 1) || !readArg(args, 0, windowId)) {
            return makeInvalidArgs(QString(Interface::Scrolling), method);
        }
        return makeOk({svc->unlinkColumn(windowId)});
    }
    if (method == QLatin1String("scrollColumnGroups")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Scrolling), method);
        }
        return makeOk({svc->scrollColumnGroups()});
    }

    return makeUnknownMethod(QString(Interface::Scrolling), method);
}

PhosphorCompositor::TransportReply EnginePlacementTransport::dispatchSettings(const QString& method,
                                                                              const QVariantList& args)
{
    SettingsService* svc = m_runtime->settingsService();
    if (!svc) {
        return makeUnavailable(QStringLiteral("SettingsService is not initialized"));
    }

    if (method == QLatin1String("getSetting")) {
        QString key;
        if (!checkArity(args, 1) || !readArg(args, 0, key)) {
            return makeInvalidArgs(QString(Interface::Settings), method);
        }
        QString error;
        const std::optional<QVariant> value = svc->getSetting(key, &error);
        if (!value) {
            return makeError(QString(kErrInvalidArgs), error.isEmpty() ? QStringLiteral("Unknown setting key") : error);
        }
        return makeOk({*value});
    }
    if (method == QLatin1String("getSettings")) {
        QStringList keys;
        if (!checkArity(args, 1) || !readArg(args, 0, keys)) {
            return makeInvalidArgs(QString(Interface::Settings), method);
        }
        return makeOk({svc->getSettings(keys)});
    }
    if (method == QLatin1String("provideRunningWindows")) {
        QString json;
        if (!checkArity(args, 1) || !readArg(args, 0, json)) {
            return makeInvalidArgs(QString(Interface::Settings), method);
        }
        svc->provideRunningWindows(json);
        return makeOk();
    }
    if (method == QLatin1String("reloadSettings")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Settings), method);
        }
        svc->reloadSettings();
        return makeOk();
    }

    return makeUnknownMethod(QString(Interface::Settings), method);
}

PhosphorCompositor::TransportReply EnginePlacementTransport::dispatchRules(const QString& method,
                                                                           const QVariantList& args)
{
    RuleService* svc = m_runtime->ruleService();
    if (!svc) {
        return makeUnavailable(QStringLiteral("RuleService is not initialized"));
    }

    if (method == QLatin1String("getAllRules")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Rules), method);
        }
        return makeOk({svc->getAllRules()});
    }
    if (method == QLatin1String("reloadRules")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Rules), method);
        }
        svc->reloadRules();
        return makeOk();
    }
    if (method == QLatin1String("windowRulesHeldOnRenumber")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Rules), method);
        }
        return makeOk({svc->windowRulesHeldOnRenumber()});
    }

    return makeUnknownMethod(QString(Interface::Rules), method);
}

PhosphorCompositor::TransportReply EnginePlacementTransport::dispatchOverlay(const QString& method,
                                                                             const QVariantList& args)
{
    OverlayControlService* ctrl = m_runtime->overlayControlService();
    if (!ctrl) {
        return makeUnavailable(QStringLiteral("OverlayControlService is not initialized"));
    }

    if (method == QLatin1String("showOverlay")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Overlay), method);
        }
        ctrl->showOverlay();
        return makeOk();
    }
    if (method == QLatin1String("hideOverlay")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Overlay), method);
        }
        ctrl->hideOverlay();
        return makeOk();
    }
    if (method == QLatin1String("isOverlayVisible")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Overlay), method);
        }
        return makeOk({ctrl->isOverlayVisible()});
    }
    if (method == QLatin1String("highlightZone")) {
        QString zoneId;
        if (!checkArity(args, 1) || !readArg(args, 0, zoneId)) {
            return makeInvalidArgs(QString(Interface::Overlay), method);
        }
        ctrl->highlightZone(zoneId);
        return makeOk();
    }
    if (method == QLatin1String("highlightZones")) {
        QStringList zoneIds;
        if (!checkArity(args, 1) || !readArg(args, 0, zoneIds)) {
            return makeInvalidArgs(QString(Interface::Overlay), method);
        }
        ctrl->highlightZones(zoneIds);
        return makeOk();
    }
    if (method == QLatin1String("clearHighlight")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Overlay), method);
        }
        ctrl->clearHighlight();
        return makeOk();
    }
    if (method == QLatin1String("showSnapAssist")) {
        QString screenId;
        PhosphorProtocol::EmptyZoneList emptyZones;
        PhosphorProtocol::SnapAssistCandidateList candidates;
        if (!checkArity(args, 3) || !readArg(args, 0, screenId) || !readArg(args, 1, emptyZones)
            || !readArg(args, 2, candidates)) {
            return makeInvalidArgs(QString(Interface::Overlay), method);
        }
        return makeOk({ctrl->showSnapAssist(screenId, emptyZones, candidates)});
    }
    if (method == QLatin1String("hideSnapAssist")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Overlay), method);
        }
        ctrl->hideSnapAssist();
        return makeOk();
    }
    if (method == QLatin1String("isSnapAssistVisible")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Overlay), method);
        }
        return makeOk({ctrl->isSnapAssistVisible()});
    }
    if (method == QLatin1String("setSnapAssistThumbnail")) {
        OverlayService* overlay = m_runtime->overlayService();
        if (!overlay) {
            return makeOk({false});
        }
        QString compositorHandle;
        int width = 0;
        int height = 0;
        QByteArray pixels;
        if (!checkArity(args, 4) || !readArg(args, 0, compositorHandle) || !readArg(args, 1, width)
            || !readArg(args, 2, height) || !readArg(args, 3, pixels)) {
            return makeInvalidArgs(QString(Interface::Overlay), method);
        }
        static constexpr int kMaxDim = PhosphorProtocol::Service::SnapAssistThumbnailMaxDimension;
        static constexpr qsizetype kMaxBytes = static_cast<qsizetype>(kMaxDim) * kMaxDim * 4 + 64;
        if (pixels.size() > kMaxBytes || QUuid::fromString(compositorHandle).isNull()) {
            return makeOk({false});
        }
        return makeOk({overlay->setSnapAssistThumbnail(compositorHandle, width, height, pixels)});
    }
    if (method == QLatin1String("setWindowThumbnailDmabuf")) {
        // Two answers, as on D-Bus: accepted, and notReady. notReady is true
        // when the importer does not know yet whether it can import, so the
        // refusal says nothing about the buffers of the caller.
        OverlayService* overlay = m_runtime->overlayService();
        if (!overlay) {
            return makeOk({false, false});
        }
        QString compositorHandle;
        int width = 0;
        int height = 0;
        uint drmFormat = 0;
        qulonglong modifier = 0;
        uint stride = 0;
        uint offset = 0;
        int fd = -1;
        int fenceFd = -1;
        if (!checkArity(args, 9) || !readArg(args, 0, compositorHandle) || !readArg(args, 1, width)
            || !readArg(args, 2, height) || !readArg(args, 3, drmFormat) || !readArg(args, 4, modifier)
            || !readArg(args, 5, stride) || !readArg(args, 6, offset) || !readFdArg(args, 7, fd)
            || !readFdArg(args, 8, fenceFd)) {
            return makeInvalidArgs(QString(Interface::Overlay), method);
        }
        static constexpr int kMaxDim = PhosphorProtocol::Service::SnapAssistThumbnailMaxDimension;
        if (width <= 0 || height <= 0 || width > kMaxDim || height > kMaxDim
            || QUuid::fromString(compositorHandle).isNull() || fd < 0) {
            return makeOk({false, false});
        }
        DmabufThumbnailDesc desc;
        desc.fd = fd;
        desc.fenceFd = fenceFd;
        desc.width = width;
        desc.height = height;
        desc.fourcc = drmFormat;
        desc.modifier = modifier;
        desc.stride = stride;
        desc.offset = offset;
        const DmabufThumbnailResult result = overlay->setWindowThumbnailDmabuf(compositorHandle, desc);
        return makeOk({result == DmabufThumbnailResult::Accepted, result == DmabufThumbnailResult::NotReady});
    }

    return makeUnknownMethod(QString(Interface::Overlay), method);
}

PhosphorCompositor::TransportReply EnginePlacementTransport::dispatchLayoutRegistry(const QString& method,
                                                                                    const QVariantList& args)
{
    LayoutService* svc = m_runtime->layoutService();
    if (!svc) {
        return makeUnavailable(QStringLiteral("LayoutService is not initialized"));
    }

    if (method == QLatin1String("getActiveLayout")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::LayoutRegistry), method);
        }
        return makeOk({svc->getActiveLayout()});
    }
    if (method == QLatin1String("getLayoutList")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::LayoutRegistry), method);
        }
        return makeOk({svc->getLayoutList()});
    }
    if (method == QLatin1String("getLayout")) {
        QString id;
        if (!checkArity(args, 1) || !readArg(args, 0, id)) {
            return makeInvalidArgs(QString(Interface::LayoutRegistry), method);
        }
        return makeOk({svc->getLayout(id)});
    }
    if (method == QLatin1String("setActiveLayout")) {
        QString id;
        if (!checkArity(args, 1) || !readArg(args, 0, id)) {
            return makeInvalidArgs(QString(Interface::LayoutRegistry), method);
        }
        svc->setActiveLayout(id);
        return makeOk();
    }
    if (method == QLatin1String("applyQuickLayout")) {
        int mode = 0;
        int number = 0;
        QString screenId;
        if (!checkArity(args, 3) || !readArg(args, 0, mode) || !readArg(args, 1, number)
            || !readArg(args, 2, screenId)) {
            return makeInvalidArgs(QString(Interface::LayoutRegistry), method);
        }
        svc->applyQuickLayout(mode, number, screenId);
        return makeOk();
    }

    return makeUnknownMethod(QString(Interface::LayoutRegistry), method);
}

PhosphorCompositor::TransportReply EnginePlacementTransport::dispatchControl(const QString& method,
                                                                             const QVariantList& args)
{
    ControlService* svc = m_runtime->controlService();
    if (!svc) {
        return makeUnavailable(QStringLiteral("ControlService is not initialized"));
    }
    if (method == QLatin1String("triggerGestureAction")) {
        QString screenId;
        int mode = 0;
        int action = 0;
        int direction = 0;
        if (!checkArity(args, 4) || !readArg(args, 0, screenId) || !readArg(args, 1, mode) || !readArg(args, 2, action)
            || !readArg(args, 3, direction)) {
            return makeInvalidArgs(QString(Interface::Control), method);
        }
        svc->triggerGestureAction(screenId, mode, action, direction);
        return makeOk();
    }
    return makeUnknownMethod(QString(Interface::Control), method);
}

} // namespace PhosphorEngineRuntime
