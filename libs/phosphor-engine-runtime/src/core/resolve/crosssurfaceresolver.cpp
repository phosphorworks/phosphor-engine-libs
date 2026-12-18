// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/CrossSurfaceResolver.h>

#include <PhosphorEngine/OverflowTarget.h>
#include <PhosphorGeometry/DirectionalNeighbor.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>

#include <QList>
#include <QRectF>
#include <QVector>
#include <utility>

namespace PhosphorEngineRuntime {

CrossSurfaceResolver::CrossSurfaceResolver(PhosphorScreens::ScreenManager* screenManager,
                                           PhosphorWorkspaces::VirtualDesktopManager* virtualDesktopManager)
    : m_screenManager(screenManager)
    , m_virtualDesktopManager(virtualDesktopManager)
{
}

QString CrossSurfaceResolver::neighborOutputInDirection(const QString& screenId, const QString& direction) const
{
    const auto dir = PhosphorGeometry::directionFromString(direction);
    if (!dir.has_value() || !m_screenManager) {
        return QString();
    }
    const QRect sourceGeom = m_screenManager->screenGeometry(screenId);
    if (!sourceGeom.isValid()) {
        return QString();
    }

    // Candidate rects for every OTHER connected output, with a parallel id map.
    QList<QRectF> candidates;
    QStringList candidateIds;
    const QStringList ids = m_screenManager->effectiveScreenIds();
    for (const QString& id : ids) {
        if (id == screenId) {
            continue;
        }
        const QRect geom = m_screenManager->screenGeometry(id);
        if (geom.isValid()) {
            candidates.append(QRectF(geom));
            candidateIds.append(id);
        }
    }

    // requireOverlap: outputs that share no perpendicular span with the source
    // (e.g. a side-by-side monitor whose center happens to sit lower) are not
    // real up/down neighbors; without the flag a vertical move at the layout
    // edge hops sideways to them (discussion #795).
    const int pick = PhosphorGeometry::directionalNeighbor(QRectF(sourceGeom), candidates, *dir, true);
    return pick < 0 ? QString() : candidateIds.at(pick);
}

int CrossSurfaceResolver::neighborDesktopInDirection(int currentDesktop, const QString& direction) const
{
    const auto dir = PhosphorGeometry::directionFromString(direction);
    if (!dir.has_value() || !m_virtualDesktopManager) {
        return 0;
    }
    return PhosphorGeometry::neighborDesktopInDirection(currentDesktop, m_virtualDesktopManager->desktopCount(),
                                                        m_virtualDesktopManager->desktopRows(), *dir);
}

QStringList CrossSurfaceResolver::orderedScreens() const
{
    if (!m_screenManager) {
        return {};
    }
    const QStringList ids = m_screenManager->effectiveScreenIds();
    QVector<PhosphorEngine::ScreenGeometryEntry> entries;
    entries.reserve(ids.size());
    for (const QString& id : ids) {
        const QRect geom = m_screenManager->screenGeometry(id);
        if (!geom.isValid()) {
            continue;
        }
        const QString physicalId = PhosphorIdentity::VirtualScreenId::extractPhysicalId(id);
        const QString connectorName = m_screenManager->physicalScreenFor(physicalId).name;
        entries.append(PhosphorEngine::ScreenGeometryEntry{id, geom, connectorName.isEmpty() ? id : connectorName});
    }
    return PhosphorEngine::orderScreensGeometrically(std::move(entries));
}

QList<int> CrossSurfaceResolver::orderedDesktopsForScreen(const QString& screenId) const
{
    if (m_workspaceDesktopsProvider) {
        const QList<int> owned = m_workspaceDesktopsProvider(screenId);
        if (!owned.isEmpty()) {
            return owned;
        }
    }
    if (!m_virtualDesktopManager) {
        return {};
    }
    const int count = m_virtualDesktopManager->desktopCount();
    QList<int> desktops;
    if (count < 1) {
        return desktops;
    }
    desktops.reserve(count);
    for (int d = 1; d <= count; ++d) {
        desktops.append(d);
    }
    return desktops;
}

void CrossSurfaceResolver::setWorkspaceDesktopsProvider(std::function<QList<int>(const QString&)> provider)
{
    m_workspaceDesktopsProvider = std::move(provider);
}

} // namespace PhosphorEngineRuntime
