// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementDBus/DBusHelpers.h>
#include <PhosphorPlacementDBus/CompositorBridgeAdaptor.h>
#include <PhosphorPlacementDBus/PlacementDBusHost.h>

#include <PhosphorEngineRuntime/Logging.h>

#include <QDBusContext>
#include <QDBusMessage>
#include <QMetaClassInfo>
#include <QMetaObject>

#include <algorithm>
#include <array>
#include <cstddef>

namespace PhosphorPlacementDBus {
namespace DbusHelpers {

using namespace PhosphorEngineRuntime;

const QDBusContext* busContext(const QObject* adaptor)
{
    QObject* const host = adaptor ? adaptor->parent() : nullptr;
    if (!host) {
        return nullptr;
    }
    const QDBusContext* context = nullptr;
    if (const auto* placementHost = qobject_cast<const PlacementDBusHost*>(host)) {
        context = static_cast<const QDBusContext*>(placementHost);
    } else {
        context = static_cast<const QDBusContext*>(host->qt_metacast("QDBusContext"));
    }
    return context && context->calledFromDBus() ? context : nullptr;
}

QString busCaller(const QObject* adaptor)
{
    const QDBusContext* const context = busContext(adaptor);
    return context ? context->message().service() : QString();
}

namespace {

bool isCallToOwnInterface(const QObject* adaptor, const QDBusMessage& message)
{
    if (message.type() != QDBusMessage::MethodCallMessage) {
        return false;
    }
    const QString called = message.interface();
    if (called.isEmpty()) {
        return true;
    }
    const QMetaObject* const meta = adaptor->metaObject();
    const int info = meta->indexOfClassInfo("D-Bus Interface");
    return info >= 0 && called == QLatin1StringView(meta->classInfo(info).value());
}

/// Fixed-capacity flat table of already-warned bus callers (at most 32 entries,
/// no hash table allocations). Once full, further distinct callers log at debug.
struct WarnedCallerTable
{
    static constexpr std::size_t kCapacity = 32;
    std::array<QString, kCapacity> callers;
    std::size_t count = 0;

    [[nodiscard]] bool contains(const QString& caller) const
    {
        return std::any_of(callers.begin(), callers.begin() + static_cast<std::ptrdiff_t>(count),
                           [&caller](const QString& entry) {
                               return entry == caller;
                           });
    }

    [[nodiscard]] bool tryInsert(const QString& caller)
    {
        if (count >= kCapacity) {
            return false;
        }
        callers[count++] = caller;
        return true;
    }
};

} // namespace

bool sendBusError(const QObject* adaptor, QDBusError::ErrorType type, const QString& message)
{
    const QDBusContext* const context = busContext(adaptor);
    if (!context || !isCallToOwnInterface(adaptor, context->message())) {
        return false;
    }
    context->sendErrorReply(type, message);
    return true;
}

std::optional<QString> busCallerOf(const QObject* adaptor, QLatin1StringView member)
{
    const QDBusContext* const context = busContext(adaptor);
    if (!context) {
        return std::nullopt;
    }
    const QDBusMessage& message = context->message();
    if (message.member() != member || !isCallToOwnInterface(adaptor, message)) {
        return std::nullopt;
    }
    return message.service();
}

bool isBridgeCaller(const QObject* adaptor, const QString& busName)
{
    const QObject* const host = adaptor ? adaptor->parent() : nullptr;
    if (!host) {
        return false;
    }
    const CompositorBridgeAdaptor* bridge = nullptr;
    if (const auto* placementHost = qobject_cast<const PlacementDBusHost*>(host)) {
        bridge = placementHost->compositorBridge();
    } else {
        bridge = host->findChild<CompositorBridgeAdaptor*>(QString(), Qt::FindDirectChildrenOnly);
    }
    return bridge && !bridge->isInProcessCompositor() && bridge->isBridgeService(busName);
}

bool admitCompositorReport(const QObject* adaptor, QLatin1StringView member)
{
    const QDBusContext* const context = busContext(adaptor);
    if (!context) {
        return true;
    }
    const QDBusMessage& message = context->message();
    if (message.member() != member || !isCallToOwnInterface(adaptor, message)) {
        return true;
    }
    const QString caller = message.service();
    if (isBridgeCaller(adaptor, caller)) {
        return true;
    }
    static WarnedCallerTable warned;
    if (warned.contains(caller)) {
        qCDebug(lcDbus) << member << "refused for" << caller;
    } else if (warned.tryInsert(caller)) {
        qCWarning(lcDbus) << member << "refused for" << caller << "- reserved for the registered compositor bridge";
    } else {
        qCDebug(lcDbus) << member << "refused for" << caller << "- reserved for the registered compositor bridge";
    }
    context->sendErrorReply(QDBusError::AccessDenied,
                            QStringLiteral("%1 is reserved for the registered compositor bridge").arg(member));
    return false;
}

} // namespace DbusHelpers
} // namespace PhosphorPlacementDBus
