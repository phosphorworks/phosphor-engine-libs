// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "config/settings/settingspreview.h"

#include <PhosphorConfig/IBackend.h>
#include <PhosphorConfig/JsonBackend.h>

#include <QJsonObject>
#include <QStringList>

namespace PhosphorEngineRuntime {

namespace {
/// @p root with the value in the group, whose name has the names of its parents.
QJsonObject withValue(QJsonObject root, const QStringList& groups, const QString& key, const QJsonValue& value)
{
    if (groups.isEmpty()) {
        root.insert(key, value);
    } else {
        root.insert(groups.first(), withValue(root.value(groups.first()).toObject(), groups.mid(1), key, value));
    }
    return root;
}
} // namespace

SettingsPreview::SettingsPreview(PhosphorConfig::IBackend* backend)
    : m_backend(dynamic_cast<PhosphorConfig::JsonBackend*>(backend))
{
}

SettingsPreview::Pause::Pause(SettingsPreview& preview)
    : m_preview(preview)
{
    if (++m_preview.m_pauses == 1 && m_preview.isActive()) {
        m_preview.apply();
    }
}

SettingsPreview::Pause::~Pause()
{
    if (--m_preview.m_pauses == 0 && m_preview.isActive()) {
        m_preview.apply();
    }
}

bool SettingsPreview::isActive() const
{
    return !m_values.isEmpty();
}

bool SettingsPreview::isPaused() const
{
    return m_pauses > 0;
}

QList<SettingsPreview::Key> SettingsPreview::keys() const
{
    return m_values.keys();
}

void SettingsPreview::setValues(const QMap<Key, QJsonValue>& values)
{
    if (m_backend && values != m_values) {
        m_values = values;
        apply();
    }
}

const QMap<SettingsPreview::Key, QJsonValue>& SettingsPreview::kept() const
{
    return m_kept;
}

void SettingsPreview::setKept(const QMap<Key, QJsonValue>& kept)
{
    if (m_backend && kept != m_kept) {
        m_kept = kept;
        apply();
    }
}

const QMap<SettingsPreview::Key, SettingsPreview::Change>& SettingsPreview::changed() const
{
    return m_changed;
}

void SettingsPreview::setChanged(const QMap<Key, Change>& changed)
{
    m_changed = changed;
}

void SettingsPreview::addChanged(const Key& key, Change change)
{
    if (m_changed.value(key, Change::Write) == Change::Write) {
        m_changed.insert(key, change);
    }
}

void SettingsPreview::apply()
{
    QJsonObject overlay;
    const auto lay = [&overlay](const QMap<Key, QJsonValue>& values) {
        for (auto it = values.cbegin(); it != values.cend(); ++it) {
            overlay = withValue(overlay, it.key().first.split(QLatin1Char('.')), it.key().second, it.value());
        }
    };
    lay(m_kept);
    if (!isPaused()) {
        lay(m_values);
    }
    m_backend->setOverlay(overlay);
}

} // namespace PhosphorEngineRuntime
