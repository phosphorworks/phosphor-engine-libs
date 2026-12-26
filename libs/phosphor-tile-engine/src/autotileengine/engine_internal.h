// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>
#include <QRect>
#include <QScreen>
#include <QVariantMap>
#include <QVector>

#include <algorithm>
#include <PhosphorEngine/NavigationContext.h>
#include <PhosphorEngine/PerScreenKeys.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorTileEngine/AutotileConfig.h>
#include <PhosphorTileEngine/PerScreenConfigResolver.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorTiles/TilingParams.h>
#include "tileenginelogging.h"

namespace PhosphorTileEngine {

using NavigationContext = PhosphorEngine::NavigationContext;
using TilingStateKey = PhosphorEngine::TilingStateKey;
namespace PerScreenKeys = PhosphorEngine::PerScreenKeys;

inline PhosphorTiles::TilingScreenInfo buildTilingScreenInfo(const QString& screenId,
                                                             const PhosphorScreens::ScreenManager* screenManager)
{
    PhosphorTiles::TilingScreenInfo screenInfo;
    screenInfo.id = screenId;
    if (QScreen* qscreen = PhosphorScreens::ScreenIdentity::findByIdOrName(screenId)) {
        const QRect geom = qscreen->geometry();
        screenInfo.portrait = geom.height() > geom.width();
        screenInfo.aspectRatio = geom.height() > 0 ? static_cast<qreal>(geom.width()) / geom.height() : 0.0;
    } else if (screenManager) {
        const QRect geom = screenManager->screenGeometry(screenId);
        if (geom.isValid()) {
            screenInfo.portrait = geom.height() > geom.width();
            screenInfo.aspectRatio =
                (geom.width() > 0 && geom.height() > 0) ? static_cast<double>(geom.width()) / geom.height() : 0.0;
        }
    }
    return screenInfo;
}

inline QVariantMap resolveAlgorithmCustomParams(const QString& screenId, const QString& algoId,
                                                const PhosphorTiles::TilingAlgorithm* algo,
                                                const AutotileConfig* config,
                                                const PerScreenConfigResolver* configResolver)
{
    QVariantMap customParams;
    if (!algo || !algo->supportsCustomParams()) {
        return customParams;
    }
    if (config) {
        const auto it = config->savedAlgorithmSettings.constFind(algoId);
        if (it != config->savedAlgorithmSettings.constEnd() && !it->customParams.isEmpty()) {
            for (auto pit = it->customParams.constBegin(); pit != it->customParams.constEnd(); ++pit) {
                if (algo->hasCustomParam(pit.key())) {
                    customParams[pit.key()] = pit.value();
                }
            }
        }
    }
    if (configResolver) {
        const QVariantMap ruleParams = configResolver->effectiveCustomParamsOverride(screenId);
        for (auto pit = ruleParams.constBegin(); pit != ruleParams.constEnd(); ++pit) {
            if (algo->hasCustomParam(pit.key())) {
                customParams[pit.key()] = pit.value();
            }
        }
    }
    return customParams;
}

template<typename T>
T* checkedCast(QObject* obj, const char* context)
{
    if (!obj)
        return nullptr;
    auto* concrete = qobject_cast<T*>(obj);
    if (!concrete) {
        qCWarning(PhosphorTileEngine::lcTileEngine) << context << ": QObject is not the expected type — skipping";
    }
    return concrete;
}

/// Whether the first @p tileCount zones are one rect repeated, which is how a
/// monocle stack looks (the monocle algorithm, or a degenerate fillArea
/// fallback on a tiny screen). A single window is ordinary tiling, so it
/// takes at least two. The count is clamped to the zone vector, because a
/// stale vector can be shorter than the tiled count.
inline bool isMonocleLayout(const QVector<QRect>& zones, int tileCount)
{
    const int count = std::min(tileCount, static_cast<int>(zones.size()));
    return count >= 2 && std::all_of(zones.begin() + 1, zones.begin() + count, [&](const QRect& z) {
               return z == zones[0];
           });
}

/// One tile of a windowsTiled or hiddenWindowsTiled batch.
inline QJsonObject tileEntry(const QString& windowId, const QString& screenId, const QRect& rect, bool monocle,
                             bool maximizedToEdges, const QString& stacking)
{
    QJsonObject entry;
    entry[QLatin1String("windowId")] = windowId;
    entry[QLatin1String("screenId")] = screenId;
    entry[QLatin1String("x")] = rect.x();
    entry[QLatin1String("y")] = rect.y();
    entry[QLatin1String("width")] = rect.width();
    entry[QLatin1String("height")] = rect.height();
    // Flag monocle entries so the effect can set KWin maximize state,
    // which makes Plasma panels recognize the window and unfloat.
    if (monocle) {
        entry[QLatin1String("monocle")] = true;
    }
    // Declared state, never measured from the rect: the compositor
    // mirrors it onto the window's maximize bit.
    if (maximizedToEdges) {
        entry[QLatin1String("maximizedToEdges")] = true;
    }
    if (!stacking.isEmpty()) {
        entry[QLatin1String("stacking")] = stacking;
    }
    return entry;
}

} // namespace PhosphorTileEngine
