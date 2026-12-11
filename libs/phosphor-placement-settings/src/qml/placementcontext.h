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
 * One value serves every QML engine of the process. Each composition of
 * the module installs its settings with setSettings() before it registers
 * its pages. When a composition goes, the module installs the settings of
 * the newest bound composition (PlacementSettingsModule), or the
 * composition installs null.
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
