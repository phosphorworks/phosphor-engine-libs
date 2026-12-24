// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "striptarget.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/ScrollingService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>

#include <algorithm>
#include <optional>
#include <utility>

namespace PhosphorPlacementIpc {

using PhosphorEngineRuntime::ScrollingService;
using PhosphorScreens::ScreenManager;

namespace {

QJsonDocument parse(const QString& json)
{
    return QJsonDocument::fromJson(json.toUtf8());
}

} // namespace

StripTarget::StripTarget(PhosphorEngineRuntime::EngineRuntime* runtime)
    : EngineTarget(runtime)
{
    ScrollingService* const service = engine()->scrollingService();
    const QStringList scrolling = service->scrollingScreens();
    for (const QString& screen : scrolling) {
        m_known.insert(screen, stripOf(screen));
    }

    // It comes for each step of a strip that scrolls, so only that one is read.
    const auto onChange = [this](const QString& screen) {
        m_changed.insert(screen);
        startTimer();
    };
    watch(service, &ScrollingService::stripChanged, onChange);
    watch(service, &ScrollingService::scrollColumnGroupsChanged, onChange);
    // The strip of another desktop or activity.
    watch(service, &ScrollingService::stripContextChanged, onChange);
    const auto onAny = [this] {
        m_isAnyChanged = true;
        startTimer();
    };
    watch(service, &ScrollingService::scrollingScreensChanged, onAny);
    // The engine gives no signal of the strip when a monitor goes, or when a screen
    // keeps its strip in a switch and only the template changes. When a desktop takes
    // the number of a removed one, it gives a signal only if the layout moves.
    ScreenManager* const screens = engine()->screenManager();
    watch(screens, &ScreenManager::screenRemoved, onAny);
    if (PhosphorWorkspaces::VirtualDesktopManager* const desktops = engine()->virtualDesktopManager()) {
        watch(desktops, &PhosphorWorkspaces::VirtualDesktopManager::desktopsChanged, onAny);
        watch(desktops, &PhosphorWorkspaces::VirtualDesktopManager::screenDesktopChanged, onAny);
    }
    // The presets and the columns of the template come from the settings, the
    // template and the rules, and a change of them alone does not change the strip.
    watch(engine()->settings(), &PhosphorEngineRuntime::Settings::settingsChanged, onAny);
    watch(engine()->ruleService(), &PhosphorEngineRuntime::RuleService::rulesChanged, onAny);
    watch(engine()->layoutService(), &PhosphorEngineRuntime::LayoutService::scrollingTemplatesChanged, onAny);
    watch(engine()->layoutManager(), &PhosphorZones::LayoutRegistry::layoutAssigned, onAny);
    // A rule can depend on the size and the shape of a screen, and on the colors.
    watch(screens, &ScreenManager::screenGeometryChanged, onAny);
    watch(screens, &ScreenManager::virtualScreenRegionsChanged, onAny);
    watch(screens, &ScreenManager::acceptedPixelSizeChanged, onAny);
    watch(engine()->settings(), &PhosphorEngineRuntime::Settings::systemColorSchemeChanged, onAny);
}

QJsonObject StripTarget::stripOf(const QString& screen) const
{
    logRead("strip");
    ScrollingService* const service = engine()->scrollingService();
    return {{QStringLiteral("model"), parse(service->stripModelJson(screen)).object()},
            {QStringLiteral("visible"), parse(service->visibleStripJson(screen)).array()},
            {QStringLiteral("blueprint"), parse(service->blueprintProgressJson(screen)).object()},
            {QStringLiteral("presets"), parse(service->presetVocabularyJson(screen)).object()},
            {QStringLiteral("groups"), parse(service->scrollColumnGroups().value(screen).toString()).array()}};
}

QJsonObject StripTarget::get(const QString& screen)
{
    const std::optional<QString> id = screenArgument(screen);
    if (!id) {
        return {};
    }
    refresh(*id);
    if (!engine()->scrollingService()->scrollingScreens().contains(*id)) {
        return fail("WRONG_MODE", QStringLiteral("the screen '%1' does not scroll").arg(*id));
    }
    return m_known.value(*id);
}

void StripTarget::refresh()
{
    refresh(QString());
}

void StripTarget::refresh(const QString& asked)
{
    stopTimer();
    if (!engine()) {
        return;
    }
    // Before the events, because a receiver of one can call the query.
    const bool isAnyChanged = std::exchange(m_isAnyChanged, false);
    QSet<QString> screens = std::exchange(m_changed, {});
    const QHash<QString, QJsonObject> before = std::exchange(m_known, {});
    const QStringList scrolling = engine()->scrollingService()->scrollingScreens();
    for (const QString& screen : scrolling) {
        const auto known = before.constFind(screen);
        const bool isRead = isAnyChanged || known == before.cend() || screen == asked || screens.contains(screen);
        m_known.insert(screen, isRead ? stripOf(screen) : *known);
        // A screen that starts to scroll changed too.
        if (known == before.cend() || *known != m_known.value(screen)) {
            screens.insert(screen);
        }
    }
    for (auto it = before.cbegin(); it != before.cend(); ++it) {
        if (!m_known.contains(it.key())) {
            screens.insert(it.key());
        }
    }
    QStringList list(screens.cbegin(), screens.cend());
    std::sort(list.begin(), list.end());
    for (const QString& screen : std::as_const(list)) {
        Q_EMIT changed({{QStringLiteral("screen"), screen}});
    }
}

QList<PhosphorIpc::IpcFunctionInfo> StripTarget::functionInfo()
{
    using namespace PhosphorIpc;
    return {
        {.name = QStringLiteral("get"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("The strip of a screen that scrolls."),
         .arguments = {{.name = QStringLiteral("screen"),
                        .description = QStringLiteral("The ID. Empty is the screen with the focus.")}},
         .result = {.description = QStringLiteral("The strip."),
                    .fields = {{.name = QStringLiteral("model"),
                                .description = QStringLiteral(
                                    "Every column with its tiles, and the part that shows, in pixels along the strip. "
                                    "The keys are the ones of PhosphorProtocol::Service::StripModelKey.")},
                               {.name = QStringLiteral("visible"),
                                .description = QStringLiteral(
                                    "The tiles that show, each with `zoneNumber`, and with x, y, width and height "
                                    "from 0 to 1.")},
                               {.name = QStringLiteral("blueprint"),
                                .description = QStringLiteral("The columns of the template: `total` and `used`.")},
                               {.name = QStringLiteral("presets"),
                                .description = QStringLiteral(
                                    "`columnWidths` and `windowHeights` for the shortcuts, from 0 to 1.")},
                               {.name = QStringLiteral("groups"),
                                .description = QStringLiteral("The groups of linked columns.")}}},
         .errors = {noScreenInfo(), {QStringLiteral("WRONG_MODE"), QStringLiteral("The screen does not scroll.")}}},
    };
}

QList<PhosphorIpc::IpcEventInfo> StripTarget::eventInfo()
{
    return {
        {.name = QString(Event::Changed),
         .description = QStringLiteral(
             "A strip can have changed, or the screen starts or stops to scroll. New pixel sizes alone, of a column "
             "or of the screen, can come with no event."),
         .arguments = {{.name = QStringLiteral("change"),
                        .description = QStringLiteral("`screen` is the ID of the screen.")}},
         .query = QStringLiteral("get")}};
}

} // namespace PhosphorPlacementIpc
