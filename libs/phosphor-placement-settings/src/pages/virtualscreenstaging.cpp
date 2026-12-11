// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "virtualscreenstaging.h"

#include "utils/dbusutils.h"
#include "utils/virtualscreenutils.h"

#include <PhosphorEngineRuntime/ConfigLogging.h>
#include <PhosphorEngineRuntime/Settings.h>

#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <QDBusMessage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace PhosphorPlacementSettings {

namespace {

/// Emit a D-Bus setVirtualScreenConfig for @p physicalScreenId carrying @p screens.
/// An empty @p screens list ≡ remove the config. Returns false when the daemon
/// answered with an error, or when the caller asked for screens and not one of
/// them survived validation, so the caller can retain the staged config for the
/// next Save.
bool pushVirtualScreenConfigToDaemon(const QString& physicalScreenId, const QVariantList& screens)
{
    QJsonObject root;
    root[QLatin1String("physicalScreenId")] = physicalScreenId;

    QJsonArray screensArr;
    for (int i = 0; i < screens.size(); ++i) {
        PhosphorScreens::VirtualScreenDef def =
            VirtualScreenUtils::variantMapToVirtualScreenDef(screens[i].toMap(), physicalScreenId, i);
        if (!def.isValid()) {
            qCWarning(lcConfig) << "Skipping invalid virtual screen def for" << physicalScreenId << "index" << i
                                << "region:" << def.region;
            continue;
        }
        QJsonObject screenObj;
        screenObj[QLatin1String("index")] = def.index;
        screenObj[QLatin1String("displayName")] = def.displayName;
        screenObj[QLatin1String("region")] = QJsonObject{{::PhosphorZones::ZoneJsonKeys::X, def.region.x()},
                                                         {::PhosphorZones::ZoneJsonKeys::Y, def.region.y()},
                                                         {::PhosphorZones::ZoneJsonKeys::Width, def.region.width()},
                                                         {::PhosphorZones::ZoneJsonKeys::Height, def.region.height()}};
        screensArr.append(screenObj);
    }
    // An empty array is the daemon's REMOVAL sentinel, which is the right
    // message only when the caller staged an empty list. Reaching empty
    // because every def failed validation means the opposite — the user asked
    // for a split and authored a bad one — and sending it anyway would delete
    // the split they already had. Refuse instead, so the verdict is false, the
    // staged config is retained and the badge stays lit.
    if (!screens.isEmpty() && screensArr.isEmpty()) {
        qCWarning(lcConfig) << "flushVirtualScreensToDaemon: every virtual screen def for" << physicalScreenId
                            << "failed validation, refusing the push rather than sending a removal";
        return false;
    }
    root[QLatin1String("screens")] = screensArr;

    const QString json = QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
    const QDBusMessage reply =
        DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::Screen),
                               QStringLiteral("setVirtualScreenConfig"), {physicalScreenId, json});
    if (reply.type() == QDBusMessage::ErrorMessage) {
        qCWarning(lcConfig) << "flushVirtualScreensToDaemon: setVirtualScreenConfig failed for" << physicalScreenId
                            << ":" << reply.errorMessage();
        return false;
    }
    return true;
}

} // namespace

VirtualScreenStaging::VirtualScreenStaging(QObject* parent)
    : QObject(parent)
{
}

QVariantList VirtualScreenStaging::savedConfig(const QString& physicalScreenId) const
{
    const QDBusMessage reply = DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::Screen),
                                                      QStringLiteral("getVirtualScreenConfig"), {physicalScreenId});
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        return {};
    }
    return virtualScreenConfigFromJson(reply.arguments().first().toString());
}

QVariantList VirtualScreenStaging::stagedConfig(const QString& physicalScreenId) const
{
    return m_staged.value(physicalScreenId);
}

bool VirtualScreenStaging::hasStagedConfig(const QString& physicalScreenId) const
{
    return m_staged.contains(physicalScreenId);
}

void VirtualScreenStaging::stage(const QString& physicalScreenId, const QVariantList& screens)
{
    m_staged.insert(physicalScreenId, screens);
    Q_EMIT edited();
}

void VirtualScreenStaging::stageRemoval(const QString& physicalScreenId)
{
    m_staged.insert(physicalScreenId, QVariantList()); // empty = remove
    Q_EMIT edited();
}

bool VirtualScreenStaging::hasStaged() const
{
    return !m_staged.isEmpty();
}

void VirtualScreenStaging::clear()
{
    m_staged.clear();
}

void VirtualScreenStaging::stageUnsplitAll(const QHash<QString, PhosphorScreens::VirtualScreenConfig>& saved)
{
    m_staged.clear();
    for (auto it = saved.cbegin(); it != saved.cend(); ++it) {
        if (!it.key().isEmpty() && it.value().hasSubdivisions()) {
            m_staged.insert(it.key(), QVariantList());
        }
    }
}

bool VirtualScreenStaging::flushToSettings(Settings& settings) const
{
    bool ok = true;
    for (auto it = m_staged.constBegin(); it != m_staged.constEnd(); ++it) {
        PhosphorScreens::VirtualScreenConfig vsConfig;
        vsConfig.physicalScreenId = it.key();
        if (!it.value().isEmpty()) {
            for (int i = 0; i < it.value().size(); ++i) {
                const PhosphorScreens::VirtualScreenDef def =
                    VirtualScreenUtils::variantMapToVirtualScreenDef(it.value()[i].toMap(), it.key(), i);
                if (!def.isValid()) {
                    qCWarning(lcConfig) << "Skipping invalid virtual screen def for" << it.key() << "index" << i
                                        << "region:" << def.region;
                    continue;
                }
                vsConfig.screens.append(def);
            }
            // The persistence twin of the guard in pushVirtualScreenConfigToDaemon:
            // an empty screen list means "no split" on disk too, so writing one
            // built from a non-empty input whose defs all failed validation
            // would persist the deletion of a split the user still has. Skip
            // the write and report, leaving the previous config on disk.
            if (vsConfig.screens.isEmpty()) {
                qCWarning(lcConfig) << "flushVirtualScreensToSettings: every virtual screen def for" << it.key()
                                    << "failed validation, leaving the saved config untouched";
                ok = false;
                continue;
            }
        }
        settings.setVirtualScreenConfig(it.key(), vsConfig);
    }
    return ok;
}

bool VirtualScreenStaging::flushToDaemon()
{
    bool ok = true;
    for (auto it = m_staged.constBegin(); it != m_staged.constEnd(); ++it) {
        if (!pushVirtualScreenConfigToDaemon(it.key(), it.value())) {
            ok = false;
        }
    }
    // Retained on failure: clearing here would leave the retry Save with
    // nothing to send while the daemon still holds the old split.
    if (ok) {
        m_staged.clear();
    }
    return ok;
}

QVariantList virtualScreenConfigFromJson(const QString& json)
{
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isObject()) {
        return {};
    }
    const QJsonArray screensArr = doc.object().value(QLatin1String("screens")).toArray();
    QVariantList result;
    for (const auto& entry : screensArr) {
        const QJsonObject screenObj = entry.toObject();
        const QJsonObject regionObj = screenObj.value(QLatin1String("region")).toObject();
        QVariantMap screen;
        screen[QStringLiteral("displayName")] = screenObj.value(QLatin1String("displayName")).toString();
        screen[QStringLiteral("x")] = regionObj.value(::PhosphorZones::ZoneJsonKeys::X).toDouble();
        screen[QStringLiteral("y")] = regionObj.value(::PhosphorZones::ZoneJsonKeys::Y).toDouble();
        screen[QStringLiteral("width")] = regionObj.value(::PhosphorZones::ZoneJsonKeys::Width).toDouble();
        screen[QStringLiteral("height")] = regionObj.value(::PhosphorZones::ZoneJsonKeys::Height).toDouble();
        screen[QStringLiteral("index")] = screenObj.value(QLatin1String("index")).toInt();
        result.append(screen);
    }
    return result;
}

} // namespace PhosphorPlacementSettings
