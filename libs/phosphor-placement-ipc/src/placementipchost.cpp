// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementIpc/PlacementIpcHost.h>

#include "bridge/bridgetarget.h"
#include "targets/assignmentstarget.h"
#include "targets/daemontarget.h"
#include "targets/desktopstarget.h"
#include "targets/layoutstarget.h"
#include "targets/modestarget.h"
#include "targets/overlaytarget.h"
#include "targets/placementtarget.h"
#include "targets/rulestarget.h"
#include "targets/screenstarget.h"
#include "targets/settingstarget.h"
#include "targets/striptarget.h"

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
        const QList<PhosphorIpc::IpcEventInfo> events = Target::eventInfo();
        target->setSubscriberCheck([this, target = QString(name), events](QLatin1StringView event) {
            return std::any_of(events.cbegin(), events.cend(), [&](const PhosphorIpc::IpcEventInfo& info) {
                return (event.isEmpty() || info.name == event) && hasSubscribers(target, info.name);
            });
        });
        entries.push_back({QString(name), target, Target::functionInfo(), events});
    }

    [[nodiscard]] bool hasSubscribers(const QString& target, const QString& event) const
    {
        return std::any_of(routers.cbegin(), routers.cend(), [&](const QPointer<PhosphorIpc::IpcRouter>& router) {
            return router && router->hasSubscribers(target, event);
        });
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
        std::vector<std::pair<QString, EngineTarget*>> targets;
        targets.reserve(entries.size());
        for (const Entry& entry : entries) {
            targets.emplace_back(entry.name, entry.target);
        }
        for (const auto& [name, target] : targets) {
            router.unregisterTarget(name, target);
        }
    }

    // The targets hold pointers into the engine. A call can run now, so they
    // are deleted later. Entry names stay so hasTarget() still answers after close().
    void close()
    {
        if (bridge) {
            bridge->setRegisteredCallback({});
            bridge->setDisconnectedCallback({});
        }
        bridge = nullptr;
        placement = nullptr;
        settings = nullptr;

        std::vector<EngineTarget*> targets;
        targets.reserve(entries.size());
        for (Entry& entry : entries) {
            if (EngineTarget* const target = std::exchange(entry.target, nullptr)) {
                targets.push_back(target);
            }
        }
        for (EngineTarget* const target : targets) {
            target->releaseAll();
            target->close();
            target->deleteLater();
        }
    }

    std::vector<Entry> entries;
    // Null when the host is the compositor.
    BridgeTarget* bridge = nullptr;
    decltype(HostOptions::isCompositor) isCompositor;
    PlacementTarget* placement = nullptr;
    SettingsTarget* settings = nullptr;
    QList<QPointer<PhosphorIpc::IpcRouter>> routers;
};

PlacementIpcHost::PlacementIpcHost(PhosphorEngineRuntime::EngineRuntime* runtime, HostOptions options, QObject* parent)
    : QObject(parent)
    , d(std::make_unique<Private>())
{
    // No parent: close() deletes them.
    auto* const daemon = options.quit || options.supportReport ? new DaemonTarget(runtime, options) : nullptr;
    if (options.mode == HostOptions::Mode::ExternalBridge) {
        d->bridge = new BridgeTarget(runtime, options);
        d->isCompositor = options.isCompositor;
    }
    auto* const modes = new ModesTarget(runtime);
    d->placement = new PlacementTarget(runtime, std::move(options));
    auto* const screens = new ScreensTarget(runtime);
    auto* const desktops = new DesktopsTarget(runtime);
    auto* const strip = new StripTarget(runtime);
    auto* const layouts = new LayoutsTarget(runtime);
    auto* const assignments = new AssignmentsTarget(runtime);
    auto* const rules = new RulesTarget(runtime);
    d->settings = new SettingsTarget(runtime);
    d->add(Target::Placement, d->placement);
    d->add(Target::Modes, modes);
    d->add(Target::Screens, screens);
    d->add(Target::Desktops, desktops);
    d->add(Target::Strip, strip);
    d->add(Target::Layouts, layouts);
    d->add(Target::Assignments, assignments);
    d->add(Target::Rules, rules);
    d->add(Target::Settings, d->settings);
    d->add(Target::Overlay, new OverlayTarget(runtime));
    if (d->bridge) {
        d->add(Target::Bridge, d->bridge);
        // Inside the signal of the engine, so that the events of a call go out
        // before its answer. Only the router of the connection knows it.
        connect(d->bridge, &BridgeTarget::signal, d->bridge, [this](const QJsonObject& event) {
            for (const QPointer<PhosphorIpc::IpcRouter>& router : std::as_const(d->routers)) {
                if (router
                    && router->sendEvent(d->bridge->bridge(), QString(Target::Bridge), QString(Event::Signal),
                                         {event})) {
                    return;
                }
            }
        });
        d->bridge->setRegisteredCallback(
            [this](const QString& name, const QString& version, const QStringList& capabilities) {
                Q_EMIT compositorBridgeRegistered(name, version, capabilities);
            });
        d->bridge->setDisconnectedCallback([this] {
            Q_EMIT compositorBridgeDisconnected();
        });
    }
    if (daemon) {
        d->add(Target::Daemon, daemon);
    }
    d->forward(Target::Placement, d->placement, &PlacementTarget::statusChanged, Event::StatusChanged);
    d->forward(Target::Placement, d->placement, &PlacementTarget::windowsChanged, Event::WindowsChanged);
    d->forward(Target::Placement, d->placement, &PlacementTarget::focusChanged, Event::FocusChanged);
    d->forward(Target::Placement, d->placement, &PlacementTarget::tilesChanged, Event::TilesChanged);
    d->forward(Target::Placement, d->placement, &PlacementTarget::shortcutsChanged, Event::ShortcutsChanged);
    d->forward(Target::Modes, modes, &ModesTarget::changed, Event::Changed);
    d->forward(Target::Modes, modes, &ModesTarget::stateChanged, Event::StateChanged);
    d->forward(Target::Screens, screens, &ScreensTarget::changed, Event::Changed);
    d->forward(Target::Desktops, desktops, &DesktopsTarget::changed, Event::Changed);
    d->forward(Target::Desktops, desktops, &DesktopsTarget::activitiesChanged, Event::ActivitiesChanged);
    d->forward(Target::Strip, strip, &StripTarget::changed, Event::Changed);
    d->forward(Target::Layouts, layouts, &LayoutsTarget::changed, Event::Changed);
    d->forward(Target::Assignments, assignments, &AssignmentsTarget::changed, Event::Changed);
    d->forward(Target::Assignments, assignments, &AssignmentsTarget::slotsChanged, Event::SlotsChanged);
    d->forward(Target::Rules, rules, &RulesTarget::changed, Event::Changed);
    d->forward(Target::Settings, d->settings, &SettingsTarget::changed, Event::Changed);
    d->forward(Target::Settings, d->settings, &SettingsTarget::applied, Event::Applied);
    connect(
        runtime, &PhosphorEngineRuntime::EngineRuntime::servicesClosing, this,
        [this] {
            const QPointer<PlacementIpcHost> self(this);
            unregister();
            if (!self) {
                return;
            }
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
    if (d->bridge && router.maxRequestLineBytes() < BridgeRequestLineBytes) {
        router.setMaxRequestLineBytes(BridgeRequestLineBytes);
    }
    if (!d->routers.contains(&router)) {
        d->routers.append(&router);
        connect(&router, &PhosphorIpc::IpcRouter::subscribersChanged, this,
                [this](const QString& name, const QString& event) {
                    for (const Private::Entry& entry : d->entries) {
                        if (entry.target && entry.name == name && d->hasSubscribers(name, event)) {
                            entry.target->subscriberCame();
                        }
                    }
                });
        connect(&router, &PhosphorIpc::IpcRouter::connectionClosed, this, [this](quint64 connection) {
            const QPointer<PlacementIpcHost> self(this);
            for (std::size_t i = 0; i < d->entries.size(); ++i) {
                if (EngineTarget* const target = d->entries[i].target) {
                    target->connectionClosed(connection);
                    if (!self) {
                        return;
                    }
                }
            }
        });
    }
    return true;
}

void PlacementIpcHost::unregister()
{
    const QPointer<PlacementIpcHost> self(this);
    const QList<QPointer<PhosphorIpc::IpcRouter>> routers = std::exchange(d->routers, {});
    for (const QPointer<PhosphorIpc::IpcRouter>& router : routers) {
        if (router) {
            disconnect(router.data(), nullptr, this, nullptr);
            d->removeFrom(*router);
            if (!self) {
                return;
            }
        }
    }
    // No connectionClosed() comes after this.
    for (std::size_t i = 0; i < d->entries.size(); ++i) {
        if (EngineTarget* const target = d->entries[i].target) {
            target->releaseAll();
            if (!self) {
                return;
            }
        }
    }
}

void PlacementIpcHost::setSessionLocked(bool locked)
{
    if (d->placement) {
        d->placement->setLocked(locked);
        d->settings->setLocked(locked);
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
    if (d->bridge && call.connectionId != 0 && call.connectionId == d->bridge->bridge()) {
        return {};
    }
    if (call.target == Target::Bridge && !(d->isCompositor && d->isCompositor(call.connectionPid))) {
        return {.kind = IpcAccess::Kind::Deny,
                .code = QString::fromLatin1(PhosphorIpc::ErrorCode::AccessDenied),
                .message = QStringLiteral("only the compositor can call the target 'bridge'")};
    }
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

CompositorBridgeInfo PlacementIpcHost::compositorBridge() const
{
    return d->bridge ? d->bridge->bridgeInfo() : CompositorBridgeInfo{};
}

} // namespace PhosphorPlacementIpc
