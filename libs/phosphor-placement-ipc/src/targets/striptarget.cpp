// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "striptarget.h"

#include "placementwrites.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/ScrollingService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorIpc/IpcProtocol.h>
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
    const QStringList scrolling = service ? service->scrollingScreens() : QStringList();
    for (const QString& screen : scrolling) {
        m_known.insert(screen, stripOf(screen));
    }

    const auto onChange = [this](const QString& screen) {
        m_changed.insert(screen);
        startTimer();
    };
    const auto onAny = [this] {
        m_isAnyChanged = true;
        startTimer();
    };
    if (service) {
        watch(service, &ScrollingService::stripChanged, onChange);
        watch(service, &ScrollingService::scrollColumnGroupsChanged, onChange);
        watch(service, &ScrollingService::stripContextChanged, onChange);
        watch(service, &ScrollingService::scrollingScreensChanged, onAny);
    }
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
    if (!service) {
        return {};
    }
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
    const ScrollingService* const service = engine()->scrollingService();
    if (!service || !service->scrollingScreens().contains(*id)) {
        return fail(Error::WrongMode.data(), QStringLiteral("the screen '%1' does not scroll").arg(*id));
    }
    return m_known.value(*id);
}

bool StripTarget::checkDelta(int delta)
{
    if (delta == 1 || delta == -1) {
        return true;
    }
    failArgument(QStringLiteral("delta"), QStringLiteral("not 1 or -1"));
    return false;
}

QJsonObject StripTarget::place(const QString& screen, const Outcome<void>& outcome, int column)
{
    if (!outcome) {
        return fail(outcome.error());
    }
    QJsonObject result{{QStringLiteral("screen"), screen}};
    if (column >= 0) {
        result.insert(QStringLiteral("column"), column);
    }
    return result;
}

template<typename Action>
QJsonObject StripTarget::withWindow(const QString& windowId, Action action)
{
    const Outcome<QString> id = findWindow(*engine(), windowId);
    if (!id) {
        return fail(id.error());
    }
    if (const Outcome<void> outcome = action(*id); !outcome) {
        return fail(outcome.error());
    }
    return {{QStringLiteral("windowId"), *id}};
}

QJsonObject StripTarget::focus(int column, const QString& screen)
{
    const std::optional<QString> id = screenArgument(screen);
    return id ? place(*id, focusColumn(*engine(), column, *id), column) : QJsonObject();
}

QJsonObject StripTarget::focusStep(int delta, const QString& screen)
{
    const std::optional<QString> id = checkDelta(delta) ? screenArgument(screen) : std::nullopt;
    if (!id) {
        return {};
    }
    const Outcome<StripPlace> next = focusNextColumn(*engine(), delta, *id);
    return next ? place(next->screen, {}, next->column) : fail(next.error());
}

QJsonObject StripTarget::moveColumn(int from, int to, const QString& screen)
{
    const std::optional<QString> id = screenArgument(screen);
    return id ? place(*id, PhosphorPlacementIpc::moveColumn(*engine(), from, to, *id)) : QJsonObject();
}

QJsonObject StripTarget::moveToTab(const QString& windowId, int column)
{
    return withWindow(windowId, [&](const QString& id) {
        return PhosphorPlacementIpc::moveToTab(*engine(), id, column);
    });
}

QJsonObject StripTarget::scroll(int delta, const QString& screen)
{
    const std::optional<QString> id = checkDelta(delta) ? screenArgument(screen) : std::nullopt;
    return id ? place(*id, scrollStrip(*engine(), delta, *id)) : QJsonObject();
}

QJsonObject StripTarget::scrollPixels(int pixels, const QString& screen)
{
    const std::optional<QString> id = screenArgument(screen);
    return id ? place(*id, scrollStripBy(*engine(), pixels, *id)) : QJsonObject();
}

QJsonObject StripTarget::toggleMaximizeToEdges(const QString& windowId)
{
    return withWindow(windowId, [this](const QString& id) {
        return PhosphorPlacementIpc::toggleMaximizeToEdges(*engine(), id);
    });
}

QJsonObject StripTarget::toggleMaximizeColumn(const QString& windowId)
{
    return withWindow(windowId, [this](const QString& id) {
        return PhosphorPlacementIpc::toggleMaximizeColumn(*engine(), id);
    });
}

QJsonObject StripTarget::link(const QString& windowId, int delta)
{
    return checkDelta(delta) ? withWindow(windowId,
                                          [&](const QString& id) {
                                              return linkColumn(*engine(), id, delta);
                                          })
                             : QJsonObject();
}

QJsonObject StripTarget::unlink(const QString& windowId)
{
    return withWindow(windowId, [this](const QString& id) {
        return unlinkColumn(*engine(), id);
    });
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
    const ScrollingService* const service = engine()->scrollingService();
    const QStringList scrolling = service ? service->scrollingScreens() : QStringList();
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
    const IpcArgumentInfo screen{.name = QStringLiteral("screen"),
                                 .description = QStringLiteral("The ID. Empty is the screen with the focus.")};
    const IpcArgumentInfo window{.name = QStringLiteral("windowId"),
                                 .description = QStringLiteral("The ID, or `active` for the window with the focus.")};
    const auto column = [](const char* name, const char* description) {
        return IpcArgumentInfo{.name = QString::fromLatin1(name),
                               .description = QString::fromLatin1(description),
                               .minimum = 0};
    };
    const auto step = [](const char* description) {
        return IpcArgumentInfo{.name = QStringLiteral("delta"),
                               .description = QString::fromLatin1(description),
                               .allowedValues = {-1, 1}};
    };
    const char* const columnDescription = "The `index` of the column in the model.";
    const IpcResultInfo screenResult{.description = QStringLiteral("The screen."),
                                     .fields = {{.name = QStringLiteral("screen"),
                                                 .description = QStringLiteral("Its ID."),
                                                 .type = QStringLiteral("string")}}};
    IpcResultInfo columnResult = screenResult;
    columnResult.description = QStringLiteral("The column with the focus.");
    columnResult.fields.append(
        {.name = QStringLiteral("column"),
         .description = QStringLiteral("Its index. Not there when the focus went to a screen that does not scroll."),
         .type = QStringLiteral("integer")});
    const IpcResultInfo windowResult{.description = QStringLiteral("The window."),
                                     .fields = {{.name = QStringLiteral("windowId"),
                                                 .description = QStringLiteral("Its ID."),
                                                 .type = QStringLiteral("string")}}};
    const IpcErrorInfo wrongMode{QString(Error::WrongMode),
                                 QStringLiteral("The screen does not scroll, or the user turned scrolling off.")};
    const IpcErrorInfo noColumn{QString(Error::NoColumn), QStringLiteral("There is no such column.")};
    const IpcErrorInfo noWindow{QString::fromLatin1(PhosphorIpc::ErrorCode::NoWindow),
                                QStringLiteral("There is no such window.")};
    const IpcErrorInfo noTarget{QString(Error::NoTarget), QStringLiteral("Nothing more is there.")};
    const IpcErrorInfo wrongDelta{QString::fromLatin1(PhosphorIpc::ErrorCode::InvalidArg),
                                  QStringLiteral("The number is not 1 or -1.")};
    const IpcErrorInfo refused{
        QString(Error::Refused),
        QStringLiteral("The engine did not do it. The detail has a `reason` where the engine gives one.")};
    const auto action = [](const char* name, const char* description, const QList<IpcArgumentInfo>& arguments,
                           const IpcResultInfo& result, const QList<IpcErrorInfo>& errors) {
        return IpcFunctionInfo{.name = QString::fromLatin1(name),
                               .lockClass = IpcLockClass::Refused,
                               .description = QString::fromLatin1(description),
                               .arguments = arguments,
                               .result = result,
                               .errors = errors};
    };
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
                                    "The keys are the ones of PhosphorProtocol::Service::StripModelKey."),
                                .type = QStringLiteral("object")},
                               {.name = QStringLiteral("visible"),
                                .description = QStringLiteral(
                                    "The tiles that show, each with `zoneNumber`, and with x, y, width and height "
                                    "from 0 to 1."),
                                .type = QStringLiteral("array")},
                               {.name = QStringLiteral("blueprint"),
                                .description = QStringLiteral("The columns of the template: `total` and `used`."),
                                .type = QStringLiteral("object")},
                               {.name = QStringLiteral("presets"),
                                .description = QStringLiteral(
                                    "`columnWidths` and `windowHeights` for the shortcuts, from 0 to 1."),
                                .type = QStringLiteral("object")},
                               {.name = QStringLiteral("groups"),
                                .description = QStringLiteral("The groups of linked columns."),
                                .type = QStringLiteral("array")}}},
         .errors = {noScreenInfo(), wrongMode}},
        action("focus", "Gives a column the focus.", {column("column", columnDescription), screen}, columnResult,
               {noScreenInfo(), wrongMode, noColumn, refused}),
        action("focusStep", "Gives the next column the focus. At the end of the strip, it can go to the next monitor.",
               {step("1 for the next column, and -1 for the one before."), screen}, columnResult,
               {noScreenInfo(), wrongMode, wrongDelta, noTarget, refused}),
        action("moveColumn", "Moves a column to the place of another one.",
               {column("from", columnDescription), column("to", "Its new index."), screen}, screenResult,
               {noScreenInfo(), wrongMode, noColumn, refused}),
        action("moveToTab", "Moves a window into a column of its screen, as a tab.",
               {window, column("column", columnDescription)}, windowResult, {noWindow, wrongMode, noColumn, refused}),
        action("scroll", "Moves the view by one step of the setting, and not the focus.",
               {step("1 for a step to the end, and -1 for one to the start."), screen}, screenResult,
               {noScreenInfo(), wrongMode, wrongDelta, noTarget, refused}),
        action("scrollPixels", "Moves the view, and not the focus.",
               {{.name = QStringLiteral("pixels"),
                 .description = QStringLiteral("The distance to the end. A negative one goes to the start."),
                 .unit = QStringLiteral("px")},
                screen},
               screenResult, {noScreenInfo(), wrongMode, noTarget, refused}),
        action("toggleMaximizeToEdges",
               "Maximizes the column of a window to the edges of the screen, or ends that, as the maximize button of a "
               "window. `maximized` tells the state.",
               {window}, windowResult, {noWindow, wrongMode, refused}),
        action("toggleMaximizeColumn",
               "Gives the column of a window the whole width of the strip with the gaps, or ends that. `maximized` "
               "does not change.",
               {window}, windowResult, {noWindow, wrongMode, refused}),
        action("link", "Links the column of a window with the next one or the one before, so that they move together.",
               {window, step("1 for the next column, and -1 for the one before.")}, windowResult,
               {noWindow, wrongMode, wrongDelta, refused}),
        action("unlink", "Takes the column of a window out of its group.", {window}, windowResult,
               {noWindow, wrongMode, refused}),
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
