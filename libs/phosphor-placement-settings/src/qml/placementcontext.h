// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <qqmlintegration.h>

class QJSEngine;
class QQmlEngine;

namespace PhosphorPlacementSettings {

/**
 * What the QML of the module reads from its composition, as the QML
 * singleton `PlacementContext`: the settings object and control session of
 * the active placement host (`settings`, `session`, `hostId`, `hostName`,
 * `hostCapabilities`, and `hasHostCapability()`).
 *
 * One pair of values serves every QML engine of the process. Each composition
 * of the module installs its settings with setSettings() and its session with
 * setSession() before it registers its pages. When a composition goes, the
 * module installs the settings and session of the newest bound composition
 * (PlacementSettingsModule), or the composition installs null.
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
    Q_PROPERTY(PhosphorPlacementControlCore::PlacementControlSession* session READ session NOTIFY sessionChanged FINAL)
    Q_PROPERTY(QString hostId READ hostId NOTIFY sessionChanged FINAL)
    Q_PROPERTY(QString hostName READ hostName NOTIFY sessionChanged FINAL)
    Q_PROPERTY(QStringList hostCapabilities READ hostCapabilities NOTIFY sessionChanged FINAL)

public:
    /// No default argument: QML makes the singleton through create().
    explicit PlacementContext(QObject* parent);
    ~PlacementContext() override;

    /// The singleton of @p engine, bound to the zone colors of that engine.
    static PlacementContext* create(QQmlEngine* engine, QJSEngine* scriptEngine);

    PhosphorEngineRuntime::Settings* settings() const;
    PhosphorPlacementControlCore::PlacementControlSession* session() const;
    QString hostId() const;
    QString hostName() const;
    QStringList hostCapabilities() const;
    Q_INVOKABLE bool hasHostCapability(const QString& capability) const;

    /// Installs @p settings for every engine of the process, and notifies
    /// each live singleton.
    static void setSettings(PhosphorEngineRuntime::Settings* settings);
    static PhosphorEngineRuntime::Settings* installedSettings();

    /// Installs @p session for every engine of the process, and notifies
    /// each live singleton.
    static void setSession(PhosphorPlacementControlCore::PlacementControlSession* session);
    static PhosphorPlacementControlCore::PlacementControlSession* installedSession();

Q_SIGNALS:
    void settingsChanged();
    void sessionChanged();

private:
    /// Gives settings() to the ZoneColorDefaults singleton of @p engine, now
    /// and on each change.
    void bindZoneColors(QQmlEngine& engine);
    void updateZoneColors();

    QPointer<QObject> m_zoneColors;
};

} // namespace PhosphorPlacementSettings
