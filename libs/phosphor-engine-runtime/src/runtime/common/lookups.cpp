// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/Lookups.h>

#include <PhosphorEngineRuntime/GeometryUtils.h>
#include <PhosphorEngineRuntime/Utils.h>

#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorZones/Layout.h>

#include <QGuiApplication>
#include <QScreen>

namespace PhosphorEngineRuntime {
namespace Lookups {

QString resolveScreenId(PhosphorScreens::ScreenManager* mgr, const QString& screenId)
{
    if (screenId.isEmpty()) {
        // Fall back to the primary screen's effective screen ID via ScreenManager
        // first so hosts with an injected IPhysicalScreenSource do not bypass it.
        const QString primaryId = Utils::primaryScreenId(mgr);
        if (!primaryId.isEmpty() && mgr) {
            const QStringList ids = mgr->virtualScreenIdsFor(primaryId);
            return ids.isEmpty() ? primaryId : ids.first();
        }
        return primaryId;
    }
    return PhosphorIdentity::VirtualScreenId::isVirtual(screenId) ? screenId
                                                                  : Utils::resolvePhysicalScreenId(mgr, screenId);
}

QRectF resolveScreenGeometry(PhosphorScreens::ScreenManager* mgr, PhosphorZones::Layout* layout,
                             const QString& screenId)
{
    if (mgr) {
        const QRect geom = mgr->screenGeometry(screenId);
        if (geom.isValid()) {
            return GeometryUtils::effectiveScreenGeometry(mgr, layout, screenId);
        }
    }
    // A virtual screen the manager does not resolve (an id left over from a
    // reconfigure) has no geometry of its own. Widened to its physical
    // monitor, zone math would run against the whole monitor for a screen
    // that no longer exists.
    if (PhosphorIdentity::VirtualScreenId::isVirtual(screenId)) {
        return {};
    }
    QScreen* screen = PhosphorScreens::ScreenIdentity::findByIdOrName(screenId);
    if (!screen && mgr) {
        screen = mgr->physicalScreenFor(screenId).qscreen;
    }
    if (screen) {
        return GeometryUtils::effectiveScreenGeometry(mgr, layout, screen);
    }
    return {};
}

QScreen* resolvePhysicalQScreen(PhosphorScreens::ScreenManager* mgr, const QString& screenId)
{
    if (mgr) {
        QScreen* screen = mgr->physicalScreenFor(screenId).qscreen;
        if (screen) {
            return screen;
        }
    }
    return PhosphorScreens::ScreenIdentity::findByIdOrName(
        PhosphorIdentity::VirtualScreenId::extractPhysicalId(screenId));
}

} // namespace Lookups
} // namespace PhosphorEngineRuntime
