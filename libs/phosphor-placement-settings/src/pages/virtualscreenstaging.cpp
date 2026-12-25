// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "virtualscreenstaging.h"

#include "utils/virtualscreenutils.h"

#include <PhosphorEngineRuntime/ConfigLogging.h>
#include <PhosphorEngineRuntime/ISettings.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <utility>

namespace PhosphorPlacementSettings {

VirtualScreenStaging::VirtualScreenStaging(const Settings* settings, QObject* parent,
                                           std::function<QString(const QString&)> screenIdResolver)
    : QObject(parent)
    , m_settings(settings)
    , m_screenIdResolver(std::move(screenIdResolver))
{
    if (m_settings) {
        connect(m_settings, &ISettings::virtualScreenConfigsChanged, this, &VirtualScreenStaging::stagingChanged);
    }
}

QVariantList VirtualScreenStaging::savedConfig(const QString& physicalScreenId) const
{
    if (!m_settings || physicalScreenId.isEmpty()) {
        return {};
    }
    PhosphorScreens::VirtualScreenConfig config = m_settings->virtualScreenConfig(physicalScreenId);
    if (!config.hasSubdivisions()) {
        const QString canonical = m_screenIdResolver ? m_screenIdResolver(physicalScreenId)
                                                     : PhosphorScreens::ScreenIdentity::idForName(physicalScreenId);
        if (!canonical.isEmpty() && canonical != physicalScreenId) {
            config = m_settings->virtualScreenConfig(canonical);
        }
    }
    return virtualScreenConfigFromModel(config);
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

QVariantList virtualScreenConfigFromModel(const PhosphorScreens::VirtualScreenConfig& config)
{
    if (!config.hasSubdivisions()) {
        return {};
    }
    QVariantList result;
    result.reserve(config.screens.size());
    for (const PhosphorScreens::VirtualScreenDef& def : config.screens) {
        QVariantMap screen;
        screen[QStringLiteral("displayName")] = def.displayName;
        screen[QStringLiteral("x")] = def.region.x();
        screen[QStringLiteral("y")] = def.region.y();
        screen[QStringLiteral("width")] = def.region.width();
        screen[QStringLiteral("height")] = def.region.height();
        screen[QStringLiteral("index")] = def.index;
        result.append(std::move(screen));
    }
    return result;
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
