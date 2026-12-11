// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "settingsvaluesource.h"

#include <PhosphorConfig/Schema.h>
#include <PhosphorEngineRuntime/Settings.h>

namespace PhosphorPlacementSettings {

SettingsValueSource::SettingsValueSource(Settings& settings, QObject* parent)
    : PhosphorControl::ConfigValueSource(parent)
    , m_settings(settings)
{
    connect(&m_settings, &Settings::valueChanged, this, &SettingsValueSource::valueChanged);
}

const PhosphorConfig::KeyDef* SettingsValueSource::keyDef(const QString& group, const QString& key) const
{
    return m_settings.schema().findKey(group, key);
}

QVariant SettingsValueSource::value(const QString& group, const QString& key) const
{
    return m_settings.value(group, key);
}

void SettingsValueSource::setValue(const QString& group, const QString& key, const QVariant& value)
{
    m_settings.setValue(group, key, value);
}

bool SettingsValueSource::isModified(const QString& group, const QString& key) const
{
    return m_settings.isKeyModified(group, key);
}

bool SettingsValueSource::commit()
{
    const bool ok = m_settings.save();
    Q_EMIT baselineChanged();
    return ok;
}

void SettingsValueSource::discard(const PhosphorControl::ConfigKeyList& keys)
{
    m_settings.discardKeys(keys);
}

void SettingsValueSource::reset(const PhosphorControl::ConfigKeyList& keys)
{
    m_settings.resetKeys(keys);
}

} // namespace PhosphorPlacementSettings
