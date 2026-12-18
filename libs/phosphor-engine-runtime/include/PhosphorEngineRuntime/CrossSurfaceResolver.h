// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengineruntime_export.h"

#include <PhosphorEngine/ICrossSurfaceResolver.h>

#include <QList>
#include <QString>
#include <QStringList>
#include <functional>

namespace PhosphorScreens {
class ScreenManager;
}
namespace PhosphorWorkspaces {
class VirtualDesktopManager;
}

namespace PhosphorEngineRuntime {

/**
 * @brief Daemon-side ICrossSurfaceResolver over the screen-topology and
 *        virtual-desktop services.
 *
 * Neighbor outputs are resolved geometrically (PhosphorGeometry::directionalNeighbor
 * over connected-output rects); neighbor desktops via the desktop-grid
 * arithmetic (PhosphorGeometry::neighborDesktopInDirection over the manager's
 * count + rows). One instance is injected into both placement engines so the
 * geometry/desktop knowledge lives in exactly one place. Borrows both services;
 * they must outlive the resolver.
 */
class PHOSPHORENGINERUNTIME_EXPORT CrossSurfaceResolver : public PhosphorEngine::ICrossSurfaceResolver
{
public:
    CrossSurfaceResolver(PhosphorScreens::ScreenManager* screenManager,
                         PhosphorWorkspaces::VirtualDesktopManager* virtualDesktopManager);

    QString neighborOutputInDirection(const QString& screenId, const QString& direction) const override;
    int neighborDesktopInDirection(int currentDesktop, const QString& direction) const override;
    QStringList orderedScreens() const override;
    QList<int> orderedDesktopsForScreen(const QString& screenId) const override;

    /// Inject the active dynamic-workspaces desktop-slice lookup so
    /// orderedDesktopsForScreen() returns a monitor's own desktop slice when
    /// dynamic workspaces are enabled. Pass nullptr to fall back to 1..desktopCount.
    void setWorkspaceDesktopsProvider(std::function<QList<int>(const QString&)> provider);

private:
    PhosphorScreens::ScreenManager* m_screenManager = nullptr;
    PhosphorWorkspaces::VirtualDesktopManager* m_virtualDesktopManager = nullptr;
    std::function<QList<int>(const QString&)> m_workspaceDesktopsProvider;
};

} // namespace PhosphorEngineRuntime
