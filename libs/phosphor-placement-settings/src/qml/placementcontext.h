// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngineRuntime/Settings.h>

#include <QObject>
#include <QPointer>
#include <qqmlintegration.h>

namespace PhosphorPlacementSettings {

/**
 * What the QML of the module reads from its composition, as the QML
 * singleton `PlacementContext`: the settings object of the session, whose
 * properties the pages read and write.
 *
 * The composition of the module installs the settings with setSettings()
 * before it registers its pages, and installs null before the settings
 * object goes. The value is the same for every QML engine of the process,
 * as the module has one session.
 */
class PlacementContext : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(PhosphorEngineRuntime::Settings* settings READ settings NOTIFY settingsChanged FINAL)

public:
    explicit PlacementContext(QObject* parent = nullptr);
    ~PlacementContext() override;

    PhosphorEngineRuntime::Settings* settings() const;

    /// Installs @p settings for every engine of the process, and notifies
    /// each live singleton.
    static void setSettings(PhosphorEngineRuntime::Settings* settings);
    static PhosphorEngineRuntime::Settings* installedSettings();

Q_SIGNALS:
    void settingsChanged();
};

} // namespace PhosphorPlacementSettings
