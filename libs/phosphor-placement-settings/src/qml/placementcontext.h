// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngineRuntime/Settings.h>

#include <QObject>
#include <QPointer>
#include <qqmlintegration.h>

class QJSEngine;
class QQmlEngine;

namespace PhosphorPlacementSettings {

/**
 * What the QML of the module reads from its composition, as the QML
 * singleton `PlacementContext`: the settings object of the session, whose
 * properties the pages read and write.
 *
 * One value serves every QML engine of the process. Each composition of
 * the module installs its settings with setSettings() before it registers
 * its pages. When a composition goes, the module installs the settings of
 * the newest bound composition (PlacementSettingsModule), or the
 * composition installs null.
 *
 * The singleton of an engine also gives the installed settings to the zone
 * colors of Phosphor.Components in that engine (the `settingsSource` of its
 * ZoneColorDefaults singleton), so that the zone previews of the pages show
 * the colors of the user. The host must not set `settingsSource` itself,
 * because the singleton writes it on each change of the settings. The engine
 * makes the singleton on its first read. A host whose first page can show a
 * zone preview reads it when the engine starts
 * (QQmlEngine::singletonInstance()). The pages import Phosphor.Components,
 * so the host supplies it. An engine without it gets a warning from QML and
 * no zone colors.
 */
class PlacementContext : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(PhosphorEngineRuntime::Settings* settings READ settings NOTIFY settingsChanged FINAL)

public:
    /// No default argument: QML makes the singleton through create().
    explicit PlacementContext(QObject* parent);
    ~PlacementContext() override;

    /// The singleton of @p engine, bound to the zone colors of that engine.
    static PlacementContext* create(QQmlEngine* engine, QJSEngine* scriptEngine);

    PhosphorEngineRuntime::Settings* settings() const;

    /// Installs @p settings for every engine of the process, and notifies
    /// each live singleton.
    static void setSettings(PhosphorEngineRuntime::Settings* settings);
    static PhosphorEngineRuntime::Settings* installedSettings();

Q_SIGNALS:
    void settingsChanged();

private:
    /// Gives settings() to the ZoneColorDefaults singleton of @p engine, now
    /// and on each change.
    void bindZoneColors(QQmlEngine& engine);
    void updateZoneColors();

    QPointer<QObject> m_zoneColors;
};

} // namespace PhosphorPlacementSettings
