// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/VirtualScreen.h>

#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorIdentity/ScreenId.h>
#include <PhosphorZones/AssignmentEntry.h>

#include <QGuiApplication>
#include <QHash>
#include <QScreen>
#include <QStringList>

namespace PhosphorEngineRuntime {
namespace Utils {

bool belongsToPhysicalScreen(const QString& storedScreenId, const QString& physicalScreenId)
{
    return PhosphorScreens::ScreenIdentity::belongsToPhysicalScreen(storedScreenId, physicalScreenId);
}

QString primaryScreenId(PhosphorScreens::ScreenManager* mgr)
{
    if (mgr) {
        const PhosphorScreens::PhysicalScreen primary = mgr->physicalScreenFor(QString());
        if (primary.isValid()) {
            return primary.identifier.isEmpty() ? primary.name : primary.identifier;
        }
        const PhosphorScreens::PhysicalScreen livePrimary = mgr->primaryScreen();
        if (livePrimary.isValid()) {
            return livePrimary.identifier.isEmpty() ? livePrimary.name : livePrimary.identifier;
        }
    }
    QScreen* primary = QGuiApplication::primaryScreen();
    return primary ? PhosphorScreens::ScreenIdentity::identifierFor(primary) : QString();
}

QString resolvePhysicalScreenId(PhosphorScreens::ScreenManager* mgr, const QString& screenIdOrName)
{
    if (screenIdOrName.isEmpty()) {
        return QString();
    }
    if (mgr) {
        const PhosphorScreens::PhysicalScreen tracked = mgr->physicalScreenFor(screenIdOrName);
        if (tracked.isValid()) {
            return tracked.identifier.isEmpty() ? tracked.name : tracked.identifier;
        }
    }
    return PhosphorScreens::ScreenIdentity::idForName(screenIdOrName);
}

void warnDuplicateScreenIds(PhosphorScreens::ScreenManager* mgr)
{
    QHash<QString, QStringList> idToConnectors;
    if (mgr) {
        const QVector<PhosphorScreens::PhysicalScreen> tracked = mgr->screens();
        for (const PhosphorScreens::PhysicalScreen& screen : tracked) {
            if (!screen.isValid()) {
                continue;
            }
            QString baseId;
            if (screen.qscreen) {
                baseId = PhosphorScreens::ScreenIdentity::baseIdentifierFor(screen.qscreen);
            } else {
                const QString id = screen.identifier.isEmpty() ? screen.name : screen.identifier;
                const int slash = id.indexOf(QLatin1Char('/'));
                baseId = (slash > 0) ? id.left(slash) : id;
            }
            idToConnectors[baseId].append(screen.name);
        }
    } else {
        for (QScreen* screen : QGuiApplication::screens()) {
            QString id = PhosphorScreens::ScreenIdentity::baseIdentifierFor(screen);
            idToConnectors[id].append(screen->name());
        }
    }
    for (auto it = idToConnectors.constBegin(); it != idToConnectors.constEnd(); ++it) {
        if (it.value().size() > 1) {
            qCInfo(lcScreen) << "Identical monitors detected for EDID ID" << it.key()
                             << "(connectors:" << it.value().join(QStringLiteral(", ")) << ")."
                             << "Using connector-disambiguated IDs for independent layout assignments.";
        }
    }
}

QString effectiveScreenIdAt(PhosphorScreens::ScreenManager* mgr, const QPoint& pos, QScreen* fallbackScreen)
{
    if (mgr) {
        QString id = mgr->effectiveScreenAt(pos);
        if (!id.isEmpty()) {
            return id;
        }
    }
    QScreen* screen = fallbackScreen;
    if (!screen) {
        screen = findScreenAtPosition(pos);
    }
    return screen ? PhosphorScreens::ScreenIdentity::identifierFor(screen) : QString();
}

qreal screenAspectRatio(PhosphorScreens::ScreenManager* mgr, const QString& screenNameOrId)
{
    // Query ScreenManager first for both physical and virtual screen IDs so
    // injected IPhysicalScreenSource hosts resolve without QGuiApplication::screens().
    if (mgr) {
        const QRect geom = mgr->screenGeometry(screenNameOrId);
        if (geom.isValid() && geom.height() > 0) {
            return static_cast<qreal>(geom.width()) / geom.height();
        }
    }

    // Fallback: physical QScreen lookup
    return screenAspectRatio(PhosphorScreens::ScreenIdentity::findByIdOrName(screenNameOrId));
}

QString contextLockKeyForModeId(const QString& modeId, const QString& screenId)
{
    if (const auto mode = PhosphorZones::AssignmentEntry::modeForWireString(modeId)) {
        return contextLockKey(static_cast<int>(*mode), screenId);
    }
    return modeId + QLatin1Char(':') + screenId;
}

} // namespace Utils
} // namespace PhosphorEngineRuntime
