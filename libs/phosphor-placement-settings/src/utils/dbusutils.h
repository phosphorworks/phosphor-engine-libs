// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/Logging.h>

#include <PhosphorProtocol/ClientHelpers.h>
#include <PhosphorProtocol/ServiceConstants.h>

#include <QDBusConnection>
#include <QDBusMessage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QObject>
#include <QStringList>

namespace PhosphorPlacementSettings::DaemonDBus {

/// Call a daemon method synchronously and return the reply.
///
/// Bounded with `PhosphorProtocol::Service::SyncCallTimeoutMs` (500 ms), the
/// shared cap for blocking daemon calls. Daemon settings handlers are
/// in-memory hash lookups, so 500 ms is "definitely something is wrong"
/// rather than an expected latency.
///
/// A forward to `ClientHelpers::syncCall`, not a second implementation: the
/// service name, object path and timeout are the protocol library's to spell,
/// and this header's own closing note is about not keeping parallel copies of
/// wire plumbing around. The alias survives only because the settings app's
/// call sites read better naming the daemon.
inline QDBusMessage callDaemon(const QString& interface, const QString& method, const QVariantList& args = {})
{
    return PhosphorProtocol::ClientHelpers::syncCall(interface, method, args);
}

/// Decode a daemon reply whose single argument is a JSON array string.
///
/// The settings app has several of these call sites and they used to disagree on
/// whether a parse failure was reported, whether the element loop guarded on
/// isObject, and whether the result list reserved. @p context names the caller in
/// the warning so a malformed payload is diagnosable from the log alone.
///
/// Returns an empty array for a D-Bus error, an empty payload, a parse failure,
/// or a document that is not an array. Everything but the empty payload warns.
/// An empty payload is a normal "nothing to report" answer, while a transport
/// error means the settings app is about to render an empty feature as though
/// the daemon had said there was nothing there. The doc here used to defer the
/// transport case to the callers on the grounds that they word it per feature;
/// none of them did, so the failure was silent at every site.
inline QJsonArray replyJsonArray(const QDBusMessage& reply, QLatin1String context)
{
    if (reply.type() == QDBusMessage::ErrorMessage) {
        qCInfo(lcCore) << context << "D-Bus call failed:" << reply.errorMessage();
        return {};
    }
    if (reply.arguments().isEmpty()) {
        return {};
    }
    const QString json = reply.arguments().at(0).toString();
    if (json.isEmpty()) {
        return {};
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        qCWarning(lcCore) << context << "reply is not valid JSON:" << parseError.errorString();
        return {};
    }
    if (!doc.isArray()) {
        qCWarning(lcCore) << context << "reply JSON is not an array";
        return {};
    }
    return doc.array();
}

/// Decode a daemon reply whose single argument is a JSON OBJECT string, with
/// the same failure taxonomy as replyJsonArray above: an empty payload is a
/// normal "nothing to report", and every other failure warns rather than
/// letting the settings app render an absent daemon as an empty feature.
inline QJsonObject replyJsonObject(const QDBusMessage& reply, QLatin1String context)
{
    if (reply.type() == QDBusMessage::ErrorMessage) {
        qCInfo(lcCore) << context << "D-Bus call failed:" << reply.errorMessage();
        return {};
    }
    if (reply.arguments().isEmpty()) {
        return {};
    }
    const QString json = reply.arguments().at(0).toString();
    if (json.isEmpty()) {
        return {};
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        qCWarning(lcCore) << context << "reply is not valid JSON:" << parseError.errorString();
        return {};
    }
    if (!doc.isObject()) {
        qCWarning(lcCore) << context << "reply JSON is not an object";
        return {};
    }
    return doc.object();
}

// The three settings-WRITE helpers that used to live here (setDaemonSettings,
// setPerScreenDaemonSetting, clearPerScreenDaemonSettings) are gone. The
// settings app writes config.json in-process, and the daemon reloads it via
// its filesystem watcher. Nothing in the tree writes a setting over D-Bus.
//
// That matters beyond dead-code hygiene. SettingsService's SETTER registry is
// hand-maintained exactly like its getter registry, and unlike the getter registry it has no
// tripwire: a key registered with a getter but no setter makes setSetting return false and
// setSettings drop it with a debug line, silently. Keeping an unused write path around is
// keeping a loaded gun for whoever wires the first page to it.

/// Connect the daemon's D-Bus signal @p signalName on @p interfaceName to
/// @p slot of @p receiver. QDBusConnection::connect takes the slot as a
/// SLOT() string, because D-Bus signals are named at run time. A failed
/// connect is logged and appended to @p failed as "<interface>.<signal>", so
/// the caller can report every missing route in one warning.
inline void subscribe(const QString& interfaceName, const QString& signalName, QObject* receiver, const char* slot,
                      QStringList& failed)
{
    const bool ok = QDBusConnection::sessionBus().connect(QString(PhosphorProtocol::Service::Name),
                                                          QString(PhosphorProtocol::Service::ObjectPath), interfaceName,
                                                          signalName, receiver, slot);
    if (!ok) {
        qCWarning(PhosphorPlacementSettings::lcCore)
            << receiver->metaObject()->className() << ": failed to connect D-Bus signal" << signalName << "on"
            << interfaceName;
        failed.append(interfaceName + QStringLiteral(".") + signalName);
    }
}

} // namespace PhosphorPlacementSettings::DaemonDBus
