// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementIpc/BridgeSignals.h>

#include <PhosphorProtocol/ServiceConstants.h>

namespace PhosphorPlacementIpc {

namespace {
namespace Interface = PhosphorProtocol::Service::Interface;

constexpr BridgeSignal kSignals[] = {
    {Interface::Overlay, QLatin1StringView("snapAssistThumbnailCacheTrimmed"), "snapAssistThumbnailCacheTrimmed()"},
    {Interface::Rules, QLatin1StringView("rulesChanged"), "rulesChanged(bool)"},
    {Interface::Screen, QLatin1StringView("virtualScreensChanged"), "virtualScreensChanged(QString)"},
    {Interface::Scrolling, QLatin1StringView("scrollEffectBehaviourChanged"),
     "scrollEffectBehaviourChanged(QVariantMap)"},
    {Interface::Scrolling, QLatin1StringView("scrollFocusScrollBlockedWindowsChanged"),
     "scrollFocusScrollBlockedWindowsChanged(QStringList)"},
    {Interface::Scrolling, QLatin1StringView("scrollingScreensChanged"),
     "scrollingScreensChanged(QStringList,bool,QStringList)"},
    {Interface::Scrolling, QLatin1StringView("stripContextChanged"), "stripContextChanged(QString,QString,QString)"},
    {Interface::Settings, QLatin1StringView("motionProfileTreeChanged"), "motionProfileTreeChanged()"},
    {Interface::Settings, QLatin1StringView("runningWindowsRequested"), "runningWindowsRequested()"},
    {Interface::Settings, QLatin1StringView("sessionIdleChanged"), "sessionIdleChanged(bool)"},
    {Interface::Settings, QLatin1StringView("settingsChanged"), "settingsChanged()"},
    {Interface::Tiling, QLatin1StringView("activeLayoutsChanged"), "activeLayoutsChanged(QVariantMap)"},
    {Interface::Tiling, QLatin1StringView("enabledChanged"), "enabledChanged(bool)"},
    {Interface::Tiling, QLatin1StringView("focusWindowRequested"), "focusWindowRequested(QString)"},
    {Interface::Tiling, QLatin1StringView("hiddenWindowsTileRequested"),
     "hiddenWindowsTileRequested(PhosphorProtocol::TileRequestList)"},
    {Interface::Tiling, QLatin1StringView("managedScreensChanged"),
     "managedScreensChanged(QStringList,bool,QVariantMap)"},
    {Interface::Tiling, QLatin1StringView("scrollTabColorsChanged"), "scrollTabColorsChanged(QString,QVariantMap)"},
    {Interface::Tiling, QLatin1StringView("scrollTabPaintOverridesChanged"),
     "scrollTabPaintOverridesChanged(QString,QVariantMap)"},
    {Interface::Tiling, QLatin1StringView("scrollTabStripsChanged"), "scrollTabStripsChanged(QString,QString)"},
    {Interface::Tiling, QLatin1StringView("windowFloatingChanged"), "windowFloatingChanged(QString,bool,QString)"},
    {Interface::Tiling, QLatin1StringView("windowsReleasedFromTiling"), "windowsReleasedFromTiling(QStringList)"},
    {Interface::Tiling, QLatin1StringView("windowsTileRequested"),
     "windowsTileRequested(PhosphorProtocol::TileRequestList)"},
    {Interface::Tiling, QLatin1StringView("windowsUntiledOnScreen"), "windowsUntiledOnScreen(QString,QStringList)"},
    {Interface::WindowDrag, QLatin1StringView("dragPolicyChanged"),
     "dragPolicyChanged(QString,PhosphorProtocol::DragPolicy)"},
    {Interface::WindowDrag, QLatin1StringView("restoreSizeDuringDragChanged"),
     "restoreSizeDuringDragChanged(QString,int,int)"},
    {Interface::WindowDrag, QLatin1StringView("snapAssistReady"),
     "snapAssistReady(QString,QString,PhosphorProtocol::EmptyZoneList)"},
    {Interface::WindowTracking, QLatin1StringView("activateWindowRequested"), "activateWindowRequested(QString)"},
    {Interface::WindowTracking, QLatin1StringView("applyGeometriesBatch"),
     "applyGeometriesBatch(PhosphorProtocol::WindowGeometryList,QString)"},
    {Interface::WindowTracking, QLatin1StringView("applyGeometryRequested"),
     "applyGeometryRequested(QString,int,int,int,int,QString,QString,bool,int)"},
    {Interface::WindowTracking, QLatin1StringView("fullscreenHandBackRequested"),
     "fullscreenHandBackRequested(QString)"},
    {Interface::WindowTracking, QLatin1StringView("moveSpecificWindowToZoneRequested"),
     "moveSpecificWindowToZoneRequested(QString,QString,int,int,int,int)"},
    {Interface::WindowTracking, QLatin1StringView("ownWorkspaceHoldChanged"), "ownWorkspaceHoldChanged(QString,bool)"},
    {Interface::WindowTracking, QLatin1StringView("parkDropped"), "parkDropped(QString,QString)"},
    {Interface::WindowTracking, QLatin1StringView("parkReseated"), "parkReseated(QString,QString)"},
    {Interface::WindowTracking, QLatin1StringView("pendingRestoresAvailable"), "pendingRestoresAvailable()"},
    {Interface::WindowTracking, QLatin1StringView("pendingRestoresChanged"), "pendingRestoresChanged()"},
    {Interface::WindowTracking, QLatin1StringView("raiseWindowsRequested"), "raiseWindowsRequested(QStringList)"},
    {Interface::WindowTracking, QLatin1StringView("setScreenDesktopRequested"),
     "setScreenDesktopRequested(QString,QString,int)"},
    {Interface::WindowTracking, QLatin1StringView("snapAllWindowsRequested"), "snapAllWindowsRequested(QString)"},
    {Interface::WindowTracking, QLatin1StringView("updatedWindowGeometriesReady"),
     "updatedWindowGeometriesReady(PhosphorProtocol::WindowGeometryList)"},
    {Interface::WindowTracking, QLatin1StringView("windowFloatingChanged"),
     "windowFloatingChanged(QString,bool,QString)"},
    {Interface::WindowTracking, QLatin1StringView("windowOutputMoveExpected"),
     "windowOutputMoveExpected(QString,QString,QString)"},
    {Interface::WindowTracking, QLatin1StringView("windowStateChanged"),
     "windowStateChanged(QString,PhosphorProtocol::WindowStateEntry)"},
    {Interface::WindowTracking, QLatin1StringView("windowWorkspaceMoveRequested"),
     "windowWorkspaceMoveRequested(QString,QString,int,QString)"},
};
} // namespace

std::span<const BridgeSignal> bridgeSignals()
{
    return kSignals;
}

} // namespace PhosphorPlacementIpc
