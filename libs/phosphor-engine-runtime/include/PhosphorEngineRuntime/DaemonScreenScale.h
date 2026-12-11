// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/ScreenScale.h>

#include <PhosphorProtocol/ClientHelpers.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <QDBusMessage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSize>
#include <QString>
#include <QtMath>

#include <cmath>

namespace PhosphorEngineRuntime {

/// The daemon's logical scale for @p screenId read out of its getScreenInfo
/// @p reply, or 0 when the call failed or answered with something no real
/// output has.
///
/// This is the per-output fractional scale the daemon's geometry sensor sees,
/// which no QScreen in a client of the daemon can give: on Wayland
/// QScreen::devicePixelRatio is the wl_output integer buffer scale (2 for a
/// 1.25 output). A virtual screen is answered for its physical output.
///
/// @p pixelSize, when given, receives the screen's size in device pixels as
/// the daemon publishes it beside the scale (for a virtual screen, its own
/// region's share), or an invalid size when the reply carries none, as a
/// daemon older than the key answers. The daemon publishes the output's mode
/// as the compositor reported it, once the report agrees with the screen
/// (@ref pixelSizeMatchesLogicalSize), or at once on a screen whose scale the
/// daemon cannot measure, or until then the size last accepted for that
/// monitor, in this session or an earlier one. With neither
/// it estimates the size as the logical size times the scale, rounded, which
/// can miss the mode by a pixel on a fractional scale. The reply's
/// pixelSizeSource says which of the three the size is.
///
/// The one parser for both the blocking queryDaemonScreenScale and an
/// asynchronous getScreenInfo reply, so that every client of the daemon
/// reads the same reply with the same bounds.
inline qreal parseDaemonScreenScale(const QDBusMessage& reply, const QString& screenId, QSize* pixelSize = nullptr)
{
    if (pixelSize) {
        *pixelSize = QSize();
    }
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        return 0.0;
    }
    const QJsonObject info = QJsonDocument::fromJson(reply.arguments().constFirst().toString().toUtf8()).object();
    const qreal scale = info.value(JsonKeys::DevicePixelRatio).toDouble(0.0);
    if (!qIsFinite(scale) || scale < MinPlausibleScreenScale || scale > MaxPlausibleScreenScale) {
        qCWarning(lcScreen) << "Ignoring implausible scale" << scale << "reported for" << screenId;
        return 0.0;
    }
    if (pixelSize) {
        const QJsonObject size = info.value(JsonKeys::PixelSize).toObject();
        const QSize reported(size.value(::PhosphorZones::ZoneJsonKeys::Width).toInt(),
                             size.value(::PhosphorZones::ZoneJsonKeys::Height).toInt());
        if (reported.width() > 0 && reported.height() > 0) {
            *pixelSize = reported;
        }
    }
    return scale;
}

/// parseDaemonScreenScale over a synchronous getScreenInfo round trip. It
/// blocks the calling thread for up to the daemon call timeout, so a caller on
/// a path that repeats (every reload, every tick) fetches asynchronously
/// instead and parses the reply with parseDaemonScreenScale.
inline qreal queryDaemonScreenScale(const QString& screenId, QSize* pixelSize = nullptr)
{
    if (screenId.isEmpty()) {
        if (pixelSize) {
            *pixelSize = QSize();
        }
        return 0.0;
    }
    return parseDaemonScreenScale(
        PhosphorProtocol::ClientHelpers::syncCall(PhosphorProtocol::Service::Interface::Screen,
                                                  QStringLiteral("getScreenInfo"), {screenId}),
        screenId, pixelSize);
}

} // namespace PhosphorEngineRuntime
