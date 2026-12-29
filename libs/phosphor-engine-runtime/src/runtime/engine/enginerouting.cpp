// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/EngineRouting.h>

#include <PhosphorEngine/PlacementModeRegistry.h>
#include <PhosphorEngine/WindowPlacement.h>
#include <PhosphorLayoutApi/ModeId.h>

namespace PhosphorEngineRuntime::EngineRouting {

Mode windowEngineMode(const Inputs& inputs, const QString& windowId, const QString& screenOverride)
{
    QString screenId = screenOverride;
    if (screenId.isEmpty()) {
        if (inputs.autotileHeldScreen && !inputs.autotileHeldScreen(windowId).isEmpty()) {
            return PhosphorZones::AssignmentEntry::Autotile;
        }
        if (inputs.scrollHeldScreen && !inputs.scrollHeldScreen(windowId).isEmpty()) {
            return PhosphorZones::AssignmentEntry::Scrolling;
        }
        if (inputs.trackedScreen) {
            screenId = inputs.trackedScreen(windowId);
        }
    }
    if (!screenId.isEmpty() && inputs.configuredMode) {
        const WindowPlace place = inputs.placeOnScreen ? inputs.placeOnScreen(windowId, screenId) : WindowPlace{};
        if (place.inView && inputs.liveMode) {
            return inputs.liveMode(screenId);
        }
        return inputs.configuredMode(screenId, place.desktop, place.activity);
    }
    return PhosphorZones::AssignmentEntry::Snapping;
}

QString windowEngineModeId(const ModeRoutingInputs& inputs, const QString& windowId, const QString& screenOverride)
{
    QString screenId = screenOverride;
    if (screenId.isEmpty()) {
        if (inputs.heldModeId) {
            const QString held = inputs.heldModeId(windowId);
            if (!held.isEmpty()) {
                return held;
            }
        }
        if (inputs.trackedScreen) {
            screenId = inputs.trackedScreen(windowId);
        }
    }
    if (!screenId.isEmpty() && inputs.configuredModeId) {
        const WindowPlace place = inputs.placeOnScreen ? inputs.placeOnScreen(windowId, screenId) : WindowPlace{};
        if (place.inView && inputs.liveModeId) {
            return inputs.liveModeId(screenId);
        }
        return inputs.configuredModeId(screenId, place.desktop, place.activity);
    }
    return inputs.fallbackModeId;
}

QString engineIdForMode(Mode mode)
{
    switch (mode) {
    case PhosphorZones::AssignmentEntry::Autotile:
        return QString(PhosphorEngine::WindowPlacement::autotileEngineId());
    case PhosphorZones::AssignmentEntry::Scrolling:
        return QString(PhosphorEngine::WindowPlacement::scrollingEngineId());
    case PhosphorZones::AssignmentEntry::Snapping:
        break;
    }
    return QString(PhosphorEngine::WindowPlacement::snapEngineId());
}

QString engineIdForModeId(const QString& modeId, const PhosphorEngine::PlacementModeRegistry* registry)
{
    if (registry && !modeId.isEmpty()) {
        if (const PhosphorEngine::PlacementEngineBase* engine = registry->engine(modeId)) {
            const QString id = engine->engineId();
            if (!id.isEmpty()) {
                return id;
            }
        }
    }
    if (modeId == PhosphorLayout::ModeId::Snapping) {
        return QString(PhosphorEngine::WindowPlacement::snapEngineId());
    }
    if (modeId == PhosphorLayout::ModeId::Autotile) {
        return QString(PhosphorEngine::WindowPlacement::autotileEngineId());
    }
    if (modeId == PhosphorLayout::ModeId::Scrolling) {
        return QString(PhosphorEngine::WindowPlacement::scrollingEngineId());
    }
    return modeId;
}

QStringList ownedFloatingWindows(QStringList candidates, const std::function<bool(const QString&)>& isFloating)
{
    candidates.removeDuplicates();
    if (!isFloating) {
        return candidates;
    }
    candidates.removeIf([&isFloating](const QString& windowId) {
        return !isFloating(windowId);
    });
    return candidates;
}

} // namespace PhosphorEngineRuntime::EngineRouting
