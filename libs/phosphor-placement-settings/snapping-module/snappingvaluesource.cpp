// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "snappingvaluesource.h"

#include <PhosphorConfig/Schema.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>

namespace PhosphorPlacementSnapping {

SnappingValueSource::SnappingValueSource(PhosphorEngineRuntime::Settings& settings,
                                         PhosphorPlacementControlCore::PlacementControlSession* session,
                                         QObject* parent)
    : PhosphorControl::ConfigValueSource(parent)
    , m_settings(settings)
    , m_session(session)
{
    connect(&m_settings, &PhosphorEngineRuntime::Settings::valueChanged, this,
            &PhosphorControl::ConfigValueSource::valueChanged);
    if (m_session != nullptr) {
        connect(m_session, &PhosphorPlacementControlCore::PlacementControlSession::settingsBaselineChanged, this,
                &PhosphorControl::ConfigValueSource::baselineChanged);
    } else {
        connect(&m_settings, &PhosphorEngineRuntime::Settings::configFileRead, this,
                &PhosphorControl::ConfigValueSource::baselineChanged);
    }
}

const PhosphorConfig::KeyDef* SnappingValueSource::keyDef(const QString& group, const QString& key) const
{
    return m_settings.schema().findKey(group, key);
}

QVariant SnappingValueSource::value(const QString& group, const QString& key) const
{
    return m_settings.value(group, key);
}

void SnappingValueSource::setValue(const QString& group, const QString& key, const QVariant& value)
{
    m_settings.setValue(group, key, value);
}

bool SnappingValueSource::isModified(const QString& group, const QString& key) const
{
    return m_settings.isKeyModified(group, key);
}

bool SnappingValueSource::commit()
{
    if (!m_settings.save()) {
        return false;
    }
    if (m_session != nullptr) {
        m_session->notifySettingsBaselineChanged();
    } else {
        Q_EMIT baselineChanged();
    }
    return true;
}

void SnappingValueSource::discard(const PhosphorControl::ConfigKeyList& keys)
{
    m_settings.discardKeys(keys);
}

void SnappingValueSource::reset(const PhosphorControl::ConfigKeyList& keys)
{
    m_settings.resetKeys(keys);
}

} // namespace PhosphorPlacementSnapping
