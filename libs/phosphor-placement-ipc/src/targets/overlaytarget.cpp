// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "overlaytarget.h"

#include "placementreads.h"
#include "placementwrites.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/OverlayControlService.h>
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorIpc/IpcProtocol.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QPoint>
#include <QUuid>

#include <algorithm>

namespace PhosphorPlacementIpc {

QJsonObject OverlayTarget::show(const QString& screen)
{
    const std::optional<QString> id = screenArgument(screen);
    if (!id) {
        return {};
    }
    if (const auto allowed = checkScreen(*engine(), *id, {ScreenMode::Snapping}); !allowed) {
        return fail(allowed.error());
    }
    if (!shownLayout(*engine(), *id)) {
        return fail({.code = QString(Error::Refused),
                     .message = QStringLiteral("the user turned the layout of the screen '%1' off").arg(*id),
                     .reason = QStringLiteral("no_layout")});
    }
    // The overlay finds the screen by a point on it.
    const QPoint center = engine()->screenManager()->screenGeometry(*id).center();
    engine()->overlayService()->showAtPosition(center.x(), center.y());
    if (!engine()->overlayService()->isVisible()) {
        return fail({.code = QString(Error::Refused),
                     .message = QStringLiteral("the overlay cannot show on '%1'").arg(*id),
                     .reason = QStringLiteral("not_shown")});
    }
    if (m_highlighter.has_value()) {
        engine()->overlayControlService()->highlightZones(m_highlighted);
    }
    return {{QStringLiteral("screen"), *id}};
}

void OverlayTarget::hide()
{
    engine()->overlayControlService()->hideOverlay();
}

void OverlayTarget::highlight(const QStringList& zones)
{
    if (zones.isEmpty()) {
        connectionClosed(connectionId());
        return;
    }
    const auto layouts = engine()->layoutManager()->layouts();
    for (const QString& zone : zones) {
        const QUuid id = QUuid::fromString(zone);
        if (std::none_of(layouts.cbegin(), layouts.cend(), [&id](const PhosphorZones::Layout* layout) {
                return layout->zoneById(id);
            })) {
            fail({.code = QString(Error::NoZone), .message = QStringLiteral("no zone '%1'").arg(zone)});
            return;
        }
    }
    engine()->overlayControlService()->clearHighlight();
    engine()->overlayControlService()->highlightZones(zones);
    m_highlighter = connectionId();
    m_highlighted = zones;
}

void OverlayTarget::connectionClosed(quint64 connection)
{
    if (m_highlighter == connection) {
        releaseAll();
    }
}

void OverlayTarget::releaseAll()
{
    if (m_highlighter.has_value() && engine()) {
        engine()->overlayControlService()->clearHighlight();
    }
    m_highlighter.reset();
    m_highlighted.clear();
}

QList<PhosphorIpc::IpcFunctionInfo> OverlayTarget::functionInfo()
{
    using namespace PhosphorIpc;
    return {
        {.name = QStringLiteral("show"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral(
             "Shows the zones of a screen until hide(). With the setting for it, each monitor shows its zones."),
         .arguments = {{.name = QStringLiteral("screen"),
                        .description = QStringLiteral("The ID. Empty is the screen with the focus.")}},
         .result = {.description = QStringLiteral("The screen."),
                    .fields = {{.name = QStringLiteral("screen"),
                                .description = QStringLiteral("Its ID."),
                                .type = QStringLiteral("string")}}},
         .errors = {noScreenInfo(),
                    {QString(Error::WrongMode),
                     QStringLiteral("The screen has no zones, or the user turned snapping off.")},
                    {QString(Error::Refused), QStringLiteral("The overlay cannot show there.")}},
         .effect = IpcEffect::Temporary},
        {.name = QStringLiteral("hide"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("Hides the zones."),
         .effect = IpcEffect::Temporary},
        {.name = QStringLiteral("highlight"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral(
             "Highlights only these zones where the overlay shows them, in place of the zones of another client. It "
             "ends when the connection closes."),
         .arguments = {{.name = QStringLiteral("zones"),
                        .description =
                            QStringLiteral("The IDs of the zones. An empty list ends the highlight of this client.")}},
         .errors = {{QString(Error::NoZone), QStringLiteral("No layout has one of the zones.")}},
         .effect = IpcEffect::Temporary},
    };
}

QList<PhosphorIpc::IpcEventInfo> OverlayTarget::eventInfo()
{
    return {};
}

} // namespace PhosphorPlacementIpc
