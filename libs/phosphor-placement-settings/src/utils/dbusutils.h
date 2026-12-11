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
/// Bounded with `PhosphorProtocol::Service::SyncCallTimeoutMs` (500 ms) — the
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

/// Send a synchronous reloadSettings call to the daemon.
/// The call is synchronous, so the daemon processes the reload (and emits its
/// settingsChanged D-Bus signal) before SettingsSession clears its m_saving
/// guard. An async call here races with that guard. The settingsChanged
/// signal can arrive after m_saving is false and start a load() that reverts
/// the assignments that were just saved.
///
/// The call itself lives in PhosphorProtocol::ClientHelpers, so that a
/// program which does not link this library makes the same call without a
/// second copy of the wire contract. Such a program has no guard to order
/// against the reply, so it uses the async form, reloadDaemonSettings.
/// @return true if the daemon acknowledged the reload. A caller that needs
///         only the ordering can ignore it. A caller that is about to fetch
///         from the daemon again cannot, for the reason that
///         notifyRulesReload gives.
inline bool notifyReload()
{
    return PhosphorProtocol::ClientHelpers::reloadDaemonSettingsBlocking();
}

/// Ask the daemon to re-read rules.json.
///
/// reloadSettings() does NOT cover this: the daemon's rule store is borrowed by
/// the settings surface it serves, and a borrowed store is never reloaded by the
/// settings reload path (the owner drives reloads). The daemon's RuleStoreWatcher
/// does eventually fold an import into the store on its own, but only once a
/// short debounce fires. This call is what makes the reload land FIRST, so the
/// settings app's immediate revert or Apply cannot fetch the pre-import set back
/// over the rules that were just imported.
///
/// Synchronous for the same reason notifyReload is: the caller reloads its own
/// in-memory state (and re-fetches rules from the daemon) immediately after, so
/// the daemon has to have adopted the new file before that fetch is dispatched.
///
/// Returns false when the call did not reach the daemon (not started, timed
/// out, no such interface). That is the case the caller has to care about: the
/// daemon's RuleStoreWatcher will still fold the import in once its debounce
/// fires, but the re-fetch the caller is about to make can beat it and answer
/// with the PRE-import rule set, quietly overwriting what was just imported.
/// Only a successful call guarantees the reload happened first. Failure is
/// warned about here, so a caller that has no recovery of its own can ignore
/// the return and still leave a trace in the log.
///
/// @return true if the daemon acknowledged the reload.
inline bool notifyRulesReload()
{
    const QDBusMessage reply =
        callDaemon(QString(PhosphorProtocol::Service::Interface::Rules), QStringLiteral("reloadRules"));
    if (reply.type() == QDBusMessage::ErrorMessage) {
        qCWarning(lcCore) << "notifyRulesReload: the daemon did not reload rules.json —" << reply.errorMessage()
                          << "; an immediate re-fetch can beat its file watcher and serve pre-import rules";
        return false;
    }
    return true;
}

/// Decode a daemon reply whose single argument is a JSON array string.
///
/// The settings app has several of these call sites and they used to disagree on
/// whether a parse failure was reported, whether the element loop guarded on
/// isObject, and whether the result list reserved. @p context names the caller in
/// the warning so a malformed payload is diagnosable from the log alone.
///
/// Returns an empty array for a D-Bus error, an empty payload, a parse failure,
/// or a document that is not an array. Everything but the empty payload warns —
/// an empty payload is a normal "nothing to report" answer, while a transport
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
// setPerScreenDaemonSetting, clearPerScreenDaemonSettings) are gone. They had no callers:
// the settings app writes config.json in-process and calls reloadSettings(), which is what
// notifyReload above is for. Nothing in the tree writes a setting over D-Bus.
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
