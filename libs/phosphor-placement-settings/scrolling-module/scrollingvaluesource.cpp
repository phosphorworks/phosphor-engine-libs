// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "scrollingvaluesource.h"

#include <PhosphorConfig/Schema.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>

namespace PhosphorPlacementScrolling {

namespace {
using CD = PhosphorEngineRuntime::ConfigDefaults;
} // namespace

ScrollingValueSource::ScrollingValueSource(PhosphorEngineRuntime::Settings& settings,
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

const PhosphorConfig::KeyDef* ScrollingValueSource::keyDef(const QString& group, const QString& key) const
{
    return m_settings.schema().findKey(group, key);
}

QVariant ScrollingValueSource::value(const QString& group, const QString& key) const
{
    return m_settings.value(group, key);
}

void ScrollingValueSource::setValue(const QString& group, const QString& key, const QVariant& value)
{
    if (group == CD::scrollingGroup() && key == CD::defaultColumnWidthKindKey()) {
        m_settings.setScrollingDefaultColumnWidthKind(value.toInt());
        return;
    }
    if (group == CD::scrollingGroup() && key == CD::defaultColumnWidthValueKey()) {
        m_settings.setScrollingDefaultColumnWidthValue(value.toDouble());
        return;
    }
    if (group == CD::scrollingTabIndicatorGroup() && key == CD::styleKey()) {
        m_settings.setScrollingTabIndicatorStyle(value.toInt());
        return;
    }
    m_settings.setValue(group, key, value);
}

bool ScrollingValueSource::isModified(const QString& group, const QString& key) const
{
    return m_settings.isKeyModified(group, key);
}

bool ScrollingValueSource::commit()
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

void ScrollingValueSource::discard(const PhosphorControl::ConfigKeyList& keys)
{
    m_settings.discardKeys(keys);
}

void ScrollingValueSource::reset(const PhosphorControl::ConfigKeyList& keys)
{
    m_settings.resetKeys(keys);
}

} // namespace PhosphorPlacementScrolling
