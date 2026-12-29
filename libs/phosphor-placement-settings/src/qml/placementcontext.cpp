// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "qml/placementcontext.h"

#include <PhosphorEngineRuntime/Settings.h>

#include <QList>
#include <QLoggingCategory>
#include <QQmlEngine>

namespace PhosphorPlacementSettings {

Q_STATIC_LOGGING_CATEGORY(lcPlacementContext, "phosphor.placementsettings.context")

namespace {

QPointer<PhosphorEngineRuntime::Settings> s_settings;
// The connection to the destroyed() signal of the installed settings.
QMetaObject::Connection s_settingsDestroyed;
QPointer<PhosphorPlacementControlCore::PlacementControlSession> s_session;
QMetaObject::Connection s_sessionDestroyed;
// The live singletons, one for each QML engine that read it. Each removes
// itself when it is destroyed.
QList<PlacementContext*> s_instances;

void notifyInstances(void (PlacementContext::*signal)())
{
    // A binding that runs on an emit can destroy another engine and its
    // singleton, so skip an instance that is gone by its turn.
    QList<QPointer<PlacementContext>> instances;
    instances.reserve(s_instances.size());
    for (PlacementContext* instance : std::as_const(s_instances)) {
        instances.append(instance);
    }
    for (const QPointer<PlacementContext>& instance : std::as_const(instances)) {
        if (instance) {
            Q_EMIT(instance.data()->*signal)();
        }
    }
}

} // namespace

PlacementContext::PlacementContext(QObject* parent)
    : QObject(parent)
{
    s_instances.append(this);
}

PlacementContext::~PlacementContext()
{
    s_instances.removeOne(this);
}

PlacementContext* PlacementContext::create(QQmlEngine* engine, QJSEngine* scriptEngine)
{
    Q_UNUSED(scriptEngine)
    auto* context = new PlacementContext(nullptr);
    if (engine != nullptr) {
        context->bindZoneColors(*engine);
    }
    return context;
}

void PlacementContext::bindZoneColors(QQmlEngine& engine)
{
    QObject* zoneColors =
        engine.singletonInstance<QObject*>(QStringLiteral("Phosphor.Components"), QStringLiteral("ZoneColorDefaults"));
    if (zoneColors == nullptr) {
        return;
    }
    // A write to a property that the object does not have adds a dynamic
    // property and changes no color, so say it once here.
    if (zoneColors->metaObject()->indexOfProperty("settingsSource") < 0) {
        qCWarning(lcPlacementContext) << "ZoneColorDefaults of Phosphor.Components has no settingsSource property."
                                      << "The zone previews show the colors of the theme.";
        return;
    }
    m_zoneColors = zoneColors;
    connect(this, &PlacementContext::settingsChanged, this, &PlacementContext::updateZoneColors);
    updateZoneColors();
}

void PlacementContext::updateZoneColors()
{
    if (m_zoneColors) {
        m_zoneColors->setProperty("settingsSource", QVariant::fromValue<QObject*>(s_settings.data()));
    }
}

PhosphorEngineRuntime::Settings* PlacementContext::settings() const
{
    return s_settings.data();
}

PhosphorPlacementControlCore::PlacementControlSession* PlacementContext::session() const
{
    return s_session.data();
}

QString PlacementContext::hostId() const
{
    return s_session ? s_session->hostId() : QString();
}

QString PlacementContext::hostName() const
{
    return s_session ? s_session->hostName() : QString();
}

QStringList PlacementContext::hostCapabilities() const
{
    return s_session ? s_session->capabilities() : QStringList();
}

bool PlacementContext::hasHostCapability(const QString& capability) const
{
    return s_session && s_session->hasCapability(capability);
}

void PlacementContext::setSettings(PhosphorEngineRuntime::Settings* settings)
{
    if (s_settings == settings) {
        return;
    }
    QObject::disconnect(s_settingsDestroyed);
    s_settings = settings;
    if (settings) {
        // Settings that go while they are installed leave null, and the
        // bindings of the pages read null, not a destroyed object.
        s_settingsDestroyed = QObject::connect(settings, &QObject::destroyed, [] {
            s_settings.clear();
            QObject::disconnect(s_settingsDestroyed);
            notifyInstances(&PlacementContext::settingsChanged);
        });
    }
    notifyInstances(&PlacementContext::settingsChanged);
}

PhosphorEngineRuntime::Settings* PlacementContext::installedSettings()
{
    return s_settings.data();
}

void PlacementContext::setSession(PhosphorPlacementControlCore::PlacementControlSession* session)
{
    if (s_session == session) {
        return;
    }
    QObject::disconnect(s_sessionDestroyed);
    s_session = session;
    if (session) {
        s_sessionDestroyed = QObject::connect(session, &QObject::destroyed, [] {
            s_session.clear();
            QObject::disconnect(s_sessionDestroyed);
            notifyInstances(&PlacementContext::sessionChanged);
        });
    }
    notifyInstances(&PlacementContext::sessionChanged);
}

PhosphorPlacementControlCore::PlacementControlSession* PlacementContext::installedSession()
{
    return s_session.data();
}

} // namespace PhosphorPlacementSettings
