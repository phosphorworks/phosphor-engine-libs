// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "placementsettingsnamespace.h"

#include <PhosphorControl/ConfigValueSource.h>

namespace PhosphorEngineRuntime {
class Settings;
} // namespace PhosphorEngineRuntime

namespace PhosphorPlacementSettings {

/// The ConfigValueSource of the settings app: the engine Settings, through its
/// generic key access (value, setValue, isKeyModified, discardKeys,
/// resetKeys). Every ConfigPage of the app binds its settings through one
/// instance of it.
class SettingsValueSource : public PhosphorControl::ConfigValueSource
{
    Q_OBJECT

public:
    explicit SettingsValueSource(Settings& settings, QObject* parent = nullptr);

    const PhosphorConfig::KeyDef* keyDef(const QString& group, const QString& key) const override;
    QVariant value(const QString& group, const QString& key) const override;
    void setValue(const QString& group, const QString& key, const QVariant& value) override;
    bool isModified(const QString& group, const QString& key) const override;
    /// Settings::save(). The pages of this app do not call it, because
    /// SettingsStagingDomain saves the whole file (see ConfigPage).
    bool commit() override;
    void discard(const PhosphorControl::ConfigKeyList& keys) override;
    void reset(const PhosphorControl::ConfigKeyList& keys) override;

private:
    Settings& m_settings;
};

} // namespace PhosphorPlacementSettings
