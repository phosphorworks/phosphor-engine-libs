// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QHash>
#include <QString>

class QObject;

namespace PhosphorEngine {

class ICrossSurfaceResolver;
class IVirtualDesktopManager;
class IWindowTrackingService;
class PlacementModeRegistry;
class WindowRegistry;

/// Non-owning host services handed to IPlacementModePlugin::createEngine().
///
/// Built-in and external mode plugins cast the QObject service pointers to the
/// interfaces they need. Keeping those fields typed as QObject* lets the core
/// engine library stay free of higher-layer dependencies.
struct PlacementModeServices
{
    IWindowTrackingService* windowTracker = nullptr;
    IVirtualDesktopManager* virtualDesktopManager = nullptr;
    WindowRegistry* windowRegistry = nullptr;
    ICrossSurfaceResolver* crossSurfaceResolver = nullptr;
    PlacementModeRegistry* modeRegistry = nullptr;

    QObject* settings = nullptr;
    QObject* layoutRegistry = nullptr;
    QObject* screenManager = nullptr;
    QObject* algorithmRegistry = nullptr;
    QObject* zoneDetector = nullptr;

    /// Optional named services supplied by a host for custom placement modes.
    QHash<QString, QObject*> extraServices{};

    [[nodiscard]] QObject* extraService(const QString& key) const
    {
        return extraServices.value(key, nullptr);
    }
};

} // namespace PhosphorEngine
