// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "qml/placementcontext.h"

#include <PhosphorEngineRuntime/Settings.h>

#include <QList>

namespace PhosphorPlacementSettings {

namespace {

QPointer<PhosphorEngineRuntime::Settings> s_settings;
// The connection to the destroyed() signal of the installed settings.
QMetaObject::Connection s_settingsDestroyed;
// The live singletons, one for each QML engine that read it. Each removes
// itself when it is destroyed.
QList<PlacementContext*> s_instances;

void notifyInstances()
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
            Q_EMIT instance->settingsChanged();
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

PhosphorEngineRuntime::Settings* PlacementContext::settings() const
{
    return s_settings.data();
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
            notifyInstances();
        });
    }
    notifyInstances();
}

PhosphorEngineRuntime::Settings* PlacementContext::installedSettings()
{
    return s_settings.data();
}

} // namespace PhosphorPlacementSettings
