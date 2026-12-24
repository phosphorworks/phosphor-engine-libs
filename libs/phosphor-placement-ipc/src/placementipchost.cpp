// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementIpc/PlacementIpcHost.h>

#include "targets/desktopstarget.h"
#include "targets/placementtarget.h"
#include "targets/screenstarget.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorIpc/IpcProtocol.h>
#include <PhosphorIpc/IpcRouter.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QLatin1StringView>
#include <QList>
#include <QPointer>

#include <algorithm>
#include <utility>
#include <vector>

namespace PhosphorPlacementIpc {

struct PlacementIpcHost::Private
{
    struct Entry
    {
        QString name;
        // Null after close(). The name stays, because the router asks
        // checkAccess() again before a late answer goes out.
        EngineTarget* target = nullptr;
        QList<PhosphorIpc::IpcFunctionInfo> functions;
        QList<PhosphorIpc::IpcEventInfo> events;
    };

    template<typename Target>
    void add(QLatin1StringView name, Target* target)
    {
        entries.push_back({QString(name), target, Target::functionInfo(), Target::eventInfo()});
    }

    // Sends the signal of the target as an event.
    template<typename Target>
    void forward(QLatin1StringView name, Target* target, void (Target::*signal)(const QJsonObject&),
                 QLatin1StringView event)
    {
        connect(target, signal, target, [this, name, event](const QJsonObject& value) {
            for (const QPointer<PhosphorIpc::IpcRouter>& router : std::as_const(routers)) {
                if (router) {
                    router->broadcastEvent(QString(name), QString(event), {value});
                }
            }
        });
    }

    void removeFrom(PhosphorIpc::IpcRouter& router)
    {
        for (const Entry& entry : entries) {
            router.unregisterTarget(entry.name, entry.target);
        }
    }

    // The targets hold pointers into the engine. A call can run now, so they
    // are deleted later.
    void close()
    {
        for (Entry& entry : entries) {
            if (EngineTarget* const target = std::exchange(entry.target, nullptr)) {
                target->close();
                target->deleteLater();
            }
        }
        placement = nullptr;
    }

    std::vector<Entry> entries;
    PlacementTarget* placement = nullptr;
    QList<QPointer<PhosphorIpc::IpcRouter>> routers;
};

PlacementIpcHost::PlacementIpcHost(PhosphorEngineRuntime::EngineRuntime* runtime, HostOptions options, QObject* parent)
    : QObject(parent)
    , d(std::make_unique<Private>())
{
    // No parent: close() deletes them.
    d->placement = new PlacementTarget(runtime, std::move(options));
    auto* const screens = new ScreensTarget(runtime);
    auto* const desktops = new DesktopsTarget(runtime);
    d->add(Target::Placement, d->placement);
    d->add(Target::Screens, screens);
    d->add(Target::Desktops, desktops);
    d->forward(Target::Placement, d->placement, &PlacementTarget::statusChanged, Event::StatusChanged);
    d->forward(Target::Screens, screens, &ScreensTarget::changed, Event::Changed);
    d->forward(Target::Desktops, desktops, &DesktopsTarget::changed, Event::Changed);
    d->forward(Target::Desktops, desktops, &DesktopsTarget::activitiesChanged, Event::ActivitiesChanged);
    connect(
        runtime, &PhosphorEngineRuntime::EngineRuntime::servicesClosing, this,
        [this] {
            unregister();
            d->close();
        },
        Qt::DirectConnection);
}

PlacementIpcHost::~PlacementIpcHost()
{
    unregister();
    d->close();
}

bool PlacementIpcHost::registerOn(PhosphorIpc::IpcRouter& router)
{
    if (!d->placement) {
        return false;
    }
    for (const Private::Entry& entry : d->entries) {
        if (!router.registerTarget(entry.name, entry.target)) {
            d->removeFrom(router);
            d->routers.removeAll(&router);
            return false;
        }
        router.setFunctionInfo(entry.name, entry.functions, entry.target);
        router.setEventInfo(entry.name, entry.events, entry.target);
    }
    if (!d->routers.contains(&router)) {
        d->routers.append(&router);
    }
    return true;
}

void PlacementIpcHost::unregister()
{
    const QList<QPointer<PhosphorIpc::IpcRouter>> routers = std::exchange(d->routers, {});
    for (const QPointer<PhosphorIpc::IpcRouter>& router : routers) {
        if (router) {
            d->removeFrom(*router);
        }
    }
}

void PlacementIpcHost::setSessionLocked(bool locked)
{
    if (d->placement) {
        d->placement->setLocked(locked);
    }
}

bool PlacementIpcHost::isSessionLocked() const
{
    return !d->placement || d->placement->isLocked();
}

bool PlacementIpcHost::hasTarget(const QString& name) const
{
    return std::any_of(d->entries.cbegin(), d->entries.cend(), [&name](const Private::Entry& entry) {
        return entry.name == name;
    });
}

PhosphorIpc::IpcAccess PlacementIpcHost::checkAccess(const PhosphorIpc::IpcCallInfo& call) const
{
    using PhosphorIpc::IpcAccess;
    using PhosphorIpc::IpcLockClass;
    if (!isSessionLocked()) {
        return {};
    }
    switch (call.lockClass.value_or(IpcLockClass::Refused)) {
    case IpcLockClass::Allowed:
        return {};
    case IpcLockClass::Reduced:
        return {.kind = IpcAccess::Kind::Reduce};
    case IpcLockClass::Refused:
        break;
    }
    return {.kind = IpcAccess::Kind::Deny,
            .code = QString::fromLatin1(PhosphorIpc::ErrorCode::SessionLocked),
            .message = QStringLiteral("the session is locked")};
}

} // namespace PhosphorPlacementIpc
