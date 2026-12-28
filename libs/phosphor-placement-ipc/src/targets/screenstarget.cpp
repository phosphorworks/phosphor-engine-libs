// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "screenstarget.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/ISettings.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsInterfaces.h>
#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorIpc/IpcProtocol.h>
#include <PhosphorProtocol/ScrollAxisEnum.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/PhysicalScreen.h>
#include <PhosphorScreens/VirtualScreen.h>

#include <QGuiApplication>
#include <QLatin1String>
#include <QMetaType>
#include <QScreen>
#include <QVariantMap>

#include <algorithm>
#include <optional>
#include <tuple>
#include <utility>

namespace PhosphorPlacementIpc {

namespace {

using PhosphorScreens::PhysicalScreen;
using PhosphorScreens::ScreenManager;
using PhosphorScreens::VirtualScreenConfig;
using PhosphorScreens::VirtualScreenDef;

QString screenId(const PhysicalScreen& screen)
{
    return screen.identifier.isEmpty() ? screen.name : screen.identifier;
}

QString screenName(const PhysicalScreen& screen)
{
    if (!screen.qscreen) {
        return screen.name;
    }
    const QString name =
        QString(screen.qscreen->manufacturer() + QLatin1Char(' ') + screen.qscreen->model()).simplified();
    return name.isEmpty() ? screen.name : name;
}

/// Resolves the configured strip axis ("horizontal" or "vertical") for a screen.
/// It checks per-screen overrides and global scrollingStripAxis, then resolves
/// Auto from work-area geometry via PhosphorProtocol::autoScrollAxisFor.
QString resolveStripAxis(const PhosphorEngineRuntime::Settings* settings, const QString& id,
                         const QString& fallbackMonitorId, const QString& outputName, std::optional<int> partIndex,
                         const QRect& availableGeometry, const QRect& geometry)
{
    using CD = PhosphorEngineRuntime::ConfigDefaults;
    int intent = settings ? settings->scrollingStripAxis() : CD::scrollingStripAxis();
    if (settings) {
        const auto loadOverrides = [settings](const QString& candidate) -> QVariantMap {
            return candidate.isEmpty() ? QVariantMap() : settings->getPerScreenScrollingSettings(candidate);
        };
        QVariantMap overrides = loadOverrides(id);
        if (overrides.isEmpty() && !fallbackMonitorId.isEmpty() && partIndex && !outputName.isEmpty()
            && outputName != fallbackMonitorId) {
            overrides = loadOverrides(PhosphorIdentity::VirtualScreenId::make(outputName, *partIndex));
        }
        if (overrides.isEmpty() && !fallbackMonitorId.isEmpty()) {
            overrides = loadOverrides(fallbackMonitorId);
        }
        if (overrides.isEmpty() && !outputName.isEmpty() && outputName != id && outputName != fallbackMonitorId) {
            overrides = loadOverrides(outputName);
        }
        const QString axisKey = QLatin1String(PhosphorEngineRuntime::PerScreenScrollingKey::StripAxis);
        const auto it = overrides.constFind(axisKey);
        if (it != overrides.constEnd() && it->typeId() != QMetaType::Bool) {
            bool ok = false;
            const int parsed = it->toInt(&ok);
            if (ok && CD::isValidScrollingStripAxis(parsed)) {
                intent = parsed;
            }
        }
    }
    if (intent == CD::scrollingStripAxisHorizontal()) {
        return QString(StripAxis::Horizontal);
    }
    if (intent == CD::scrollingStripAxisVertical()) {
        return QString(StripAxis::Vertical);
    }
    const QRect area = availableGeometry.isEmpty() ? geometry : availableGeometry;
    if (area.isEmpty()) {
        return {};
    }
    return PhosphorProtocol::autoScrollAxisFor(area.width(), area.height()) == PhosphorProtocol::ScrollAxis::Vertical
        ? QString(StripAxis::Vertical)
        : QString(StripAxis::Horizontal);
}

} // namespace

ScreensTarget::ScreensTarget(PhosphorEngineRuntime::EngineRuntime* runtime)
    : EngineTarget(runtime)
    , m_known(screens())
{
    ScreenManager* const manager = engine()->screenManager();
    watch(manager, &ScreenManager::screenAdded);
    watch(manager, &ScreenManager::screenRemoved);
    watch(manager, &ScreenManager::screenGeometryChanged);
    watch(manager, &ScreenManager::availableGeometryChanged);
    watch(manager, &ScreenManager::virtualScreensChanged);
    watch(manager, &ScreenManager::virtualScreenRegionsChanged);
    watch(manager, &ScreenManager::screenIdentifierChanged);
    watch(manager, &ScreenManager::acceptedPixelSizeChanged);
    // Without an accepted size, the pixel size comes from the scale.
    watch(manager, &ScreenManager::logicalScaleChanged);
    watch(manager, &ScreenManager::logicalScaleSensorMapped);
    watch(qGuiApp, &QGuiApplication::primaryScreenChanged);
    if (PhosphorEngineRuntime::Settings* const settings = engine()->settings()) {
        watch(settings, &PhosphorEngineRuntime::ISettings::scrollingStripAxisChanged);
        watch(settings, &PhosphorEngineRuntime::ISettings::perScreenScrollingSettingsChanged);
    }
}

QList<ScreenInfo> ScreensTarget::screens() const
{
    QList<ScreenInfo> result;
    if (!engine()) {
        return result;
    }
    ScreenManager* const manager = engine()->screenManager();
    const PhosphorEngineRuntime::Settings* const settings = engine()->settings();
    const QString primary = PhosphorEngineRuntime::Utils::primaryScreenId(manager);
    const QVector<PhysicalScreen> monitors = manager->screens();
    result.reserve(monitors.size());
    for (const PhysicalScreen& monitor : monitors) {
        const qreal scale = monitor.qscreen ? manager->logicalScale(monitor.qscreen) : 1.0;
        const auto resolvePixelSize = [manager, scale](const QString& id, const QRect& geom) {
            const std::optional<QSize> known = manager->pixelSize(id);
            const QSize size = known.value_or(QSize(qRound(geom.width() * scale), qRound(geom.height() * scale)));
            return std::pair<QSize, bool>{size, known.has_value()};
        };

        ScreenInfo info;
        info.screen = screenId(monitor);
        info.output = monitor.name;
        info.name = screenName(monitor);
        info.geometry = manager->screenGeometry(info.screen);
        info.availableGeometry = manager->screenAvailableGeometry(info.screen);
        info.primary = info.screen == primary;
        std::tie(info.pixelSize, info.pixelSizeKnown) = resolvePixelSize(info.screen, info.geometry);
        info.stripAxis = resolveStripAxis(settings, info.screen, QString(), info.output, std::nullopt,
                                          info.availableGeometry, info.geometry);
        if (manager->hasVirtualScreens(info.screen)) {
            const VirtualScreenConfig config = manager->virtualScreenConfig(info.screen);
            for (const VirtualScreenDef& def : config.screens) {
                const QRect partGeom = manager->screenGeometry(def.id);
                const QRect partAvailable = manager->screenAvailableGeometry(def.id);
                const auto [partPixelSize, partPixelKnown] = resolvePixelSize(def.id, partGeom);
                info.parts.append(ScreenPart{.screen = def.id,
                                             .index = def.index,
                                             .name = def.displayName,
                                             .region = def.region,
                                             .geometry = partGeom,
                                             .availableGeometry = partAvailable,
                                             .primary = info.primary && info.parts.isEmpty(),
                                             .pixelSize = partPixelSize,
                                             .pixelSizeKnown = partPixelKnown,
                                             .stripAxis = resolveStripAxis(settings, def.id, info.screen, info.output,
                                                                           def.index, partAvailable, partGeom)});
            }
        }
        result.append(info);
    }
    return result;
}

QJsonArray ScreensTarget::list()
{
    refresh();
    return listToJson(screens());
}

QJsonObject ScreensTarget::get(const QString& screen)
{
    refresh();
    const QString id = screen.isEmpty() && engine() ? engine()->focusedScreenId() : screen;
    const QList<ScreenInfo> monitors = screens();
    for (const ScreenInfo& monitor : monitors) {
        if (monitor.screen == id) {
            return monitor.toJson();
        }
        for (const ScreenPart& part : monitor.parts) {
            if (part.screen == id) {
                return ScreenInfo{.screen = part.screen,
                                  .output = monitor.output,
                                  .name = part.name,
                                  .geometry = part.geometry,
                                  .availableGeometry = part.availableGeometry,
                                  .primary = part.primary,
                                  .pixelSize = part.pixelSize,
                                  .pixelSizeKnown = part.pixelSizeKnown,
                                  .stripAxis = part.stripAxis,
                                  .parts = {},
                                  .monitor = monitor.screen,
                                  .index = part.index,
                                  .region = part.region}
                    .toJson();
            }
        }
    }
    return fail(PhosphorIpc::ErrorCode::NoScreen, QStringLiteral("no screen '%1'").arg(id));
}

QJsonObject ScreensTarget::setVirtual(const QString& screen, const QJsonArray& parts)
{
    const QString argument = QStringLiteral("parts");
    const std::optional<QString> monitor = monitorArgument(screen);
    if (!monitor) {
        return {};
    }
    const QString& id = *monitor;
    ScreenManager* const manager = engine()->screenManager();

    VirtualScreenConfig config;
    config.physicalScreenId = id;
    config.screens.reserve(parts.size());
    for (int i = 0; i < parts.size(); ++i) {
        if (!parts.at(i).isObject()) {
            return failArgument(argument, QStringLiteral("a part is an object"), i);
        }
        const QJsonObject part = parts.at(i).toObject();
        // The file keeps the order of the parts and not their numbers. A client
        // can send the parts of list() back.
        const QJsonValue index = part.value(QLatin1StringView("index"));
        if (!index.isUndefined() && index.toDouble(-1) != i) {
            return failArgument(argument, QStringLiteral("'index' is not the position in the list"), i,
                                QStringLiteral("index"));
        }
        const QJsonValue name = part.value(QLatin1StringView("name"));
        if (!name.isUndefined() && !name.isString()) {
            return failArgument(argument, QStringLiteral("'name' is a text"), i, QStringLiteral("name"));
        }
        const std::optional<QRectF> region = rectFromJson(part.value(QLatin1StringView("region")));
        if (!region) {
            return failArgument(argument, QStringLiteral("'region' needs the numbers x, y, width and height"), i,
                                QStringLiteral("region"));
        }
        VirtualScreenDef def;
        def.id = PhosphorIdentity::VirtualScreenId::make(id, i);
        def.physicalScreenId = id;
        def.displayName = name.toString();
        if (def.displayName.isEmpty()) {
            def.displayName = PhosphorEngineRuntime::ConfigDefaults::defaultVirtualScreenName(i);
        }
        def.region = *region;
        def.index = i;
        if (!def.isValid()) {
            return failArgument(argument, QStringLiteral("'region' is not inside of the monitor, from 0 to 1"), i,
                                QStringLiteral("region"));
        }
        config.screens.append(def);
    }
    QString problem;
    if (!VirtualScreenConfig::isValid(config, id, manager->maxVirtualScreensPerPhysical(), &problem)) {
        return failArgument(argument, problem);
    }

    if (!engine()->settings()->saveVirtualScreenConfig(id, config)) {
        return fail(PhosphorIpc::ErrorCode::WriteFailed, QStringLiteral("cannot write the settings"));
    }
    // The event comes before the answer, so that a client that waits for the
    // answer has the new state.
    refresh();
    return get(id);
}

void ScreensTarget::refresh()
{
    stopTimer();
    if (!engine()) {
        return;
    }
    logRead("screens");
    const QList<ScreenInfo> now = screens();
    QJsonArray changedIds;
    QJsonArray removedIds;
    for (const ScreenInfo& screen : now) {
        if (!m_known.contains(screen)) {
            changedIds.append(screen.screen);
        }
    }
    for (const ScreenInfo& screen : std::as_const(m_known)) {
        if (std::none_of(now.cbegin(), now.cend(), [&screen](const ScreenInfo& other) {
                return other.screen == screen.screen;
            })) {
            removedIds.append(screen.screen);
        }
    }
    m_known = now;
    if (changedIds.isEmpty() && removedIds.isEmpty()) {
        return;
    }
    Q_EMIT changed({{QStringLiteral("revision"), ++m_revision},
                    {QStringLiteral("changed"), changedIds},
                    {QStringLiteral("removed"), removedIds}});
}

QList<PhosphorIpc::IpcFunctionInfo> ScreensTarget::functionInfo()
{
    using namespace PhosphorIpc;
    const IpcErrorInfo noScreen{QString::fromLatin1(ErrorCode::NoScreen), QStringLiteral("There is no such screen.")};
    const QList<IpcResultField> fields{
        {.name = QStringLiteral("screen"),
         .description = QStringLiteral("The ID for each argument `screen`."),
         .type = QStringLiteral("string")},
        {.name = QStringLiteral("output"),
         .description = QStringLiteral("The name of the connector."),
         .type = QStringLiteral("string")},
        {.name = QStringLiteral("name"),
         .description = QStringLiteral("The name for the user."),
         .type = QStringLiteral("string")},
        {.name = QStringLiteral("geometry"),
         .description = QStringLiteral("x, y, width and height."),
         .type = QStringLiteral("object")},
        {.name = QStringLiteral("availableGeometry"),
         .description = QStringLiteral("The area without the panels."),
         .type = QStringLiteral("object")},
        {.name = QStringLiteral("primary"),
         .description = QStringLiteral("Whether it is the primary screen."),
         .type = QStringLiteral("boolean")},
        {.name = QStringLiteral("pixelSize"),
         .description = QStringLiteral("Width and height in device pixels, when known or estimated."),
         .type = QStringLiteral("object")},
        {.name = QStringLiteral("pixelSizeKnown"),
         .description = QStringLiteral("Whether `pixelSize` comes from an accepted report or seed."),
         .type = QStringLiteral("boolean")},
        {.name = QStringLiteral("stripAxis"),
         .description = QStringLiteral(
             "The configured scrolling strip axis (`horizontal` or `vertical`) from settings and geometry. "
             "Excludes per-desktop and per-activity rules. The reply omits it when geometry is empty under Auto."),
         .type = QStringLiteral("string")},
        {.name = QStringLiteral("parts"),
         .description = QStringLiteral("The parts of a split monitor, each with its ID, index, name, region "
                                       "from 0 to 1, geometry, availableGeometry, primary, pixelSize, "
                                       "pixelSizeKnown and stripAxis."),
         .type = QStringLiteral("array")},
    };
    QList<IpcResultField> oneScreen = fields;
    oneScreen += {
        {.name = QStringLiteral("monitor"),
         .description = QStringLiteral("Only for a part: the ID of its monitor."),
         .type = QStringLiteral("string")},
        {.name = QStringLiteral("index"),
         .description = QStringLiteral("Only for a part: its number in the ID."),
         .type = QStringLiteral("integer")},
        {.name = QStringLiteral("region"),
         .description = QStringLiteral("Only for a part: its share of the monitor, from 0 to 1."),
         .type = QStringLiteral("object")},
    };
    return {
        {.name = QStringLiteral("list"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("The monitors, with their parts."),
         .result = {.description = QStringLiteral("One entry for each monitor."), .fields = fields}},
        {.name = QStringLiteral("get"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral(
             "One monitor, or one part of a monitor. The event changed has the ID of a monitor that changed. No event "
             "tells that an empty `screen` is another one, because placement.focusChanged tells only another window."),
         .arguments = {{.name = QStringLiteral("screen"),
                        .description = QStringLiteral("The ID. Empty is the screen with the focus.")}},
         .result = {.description = QStringLiteral("The monitor, with `parts`, or the part, with `monitor`."),
                    .fields = oneScreen},
         .errors = {noScreen}},
        {.name = QStringLiteral("setVirtual"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("Splits a monitor into parts, or removes the split."),
         .arguments =
             {{.name = QStringLiteral("screen"),
               .description = QStringLiteral("The ID of the monitor. Empty is the one with the focus.")},
              {.name = QStringLiteral("parts"),
               .description = QStringLiteral(
                   "Two or more objects with `region` ({x, y, width, height} from 0 to 1), and optionally "
                   "`name`. The position in the list is the number in the ID. An empty list removes the split.")}},
         .result = {.description = QStringLiteral("The monitor."), .fields = fields},
         .errors = {noScreen,
                    {QString::fromLatin1(ErrorCode::InvalidArg),
                     QStringLiteral("The parts are wrong. The detail names the entry and its member.")},
                    {QString::fromLatin1(ErrorCode::WriteFailed),
                     QStringLiteral("The settings file was not written. The old parts stay.")}},
         .effect = IpcEffect::Saved},
    };
}

QList<PhosphorIpc::IpcEventInfo> ScreensTarget::eventInfo()
{
    return {{.name = QString(Event::Changed),
             .description = QStringLiteral("Monitors came, went or changed, or a split changed."),
             .arguments = {{.name = QStringLiteral("change"),
                            .description = QStringLiteral(
                                "`revision` grows by one with each event. `changed` and `removed` have the IDs of "
                                "monitors.")}},
             .query = QStringLiteral("list")}};
}

} // namespace PhosphorPlacementIpc
