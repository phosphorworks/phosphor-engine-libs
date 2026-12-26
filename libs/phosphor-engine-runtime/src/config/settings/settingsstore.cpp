// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "config/settings/settingsstore.h"

#include "config/configmistakes_p.h"
#include "config/settings/settingspreview.h"

#include <PhosphorConfig/IBackend.h>
#include <PhosphorConfig/JsonBackend.h>

#include <QJsonObject>
#include <QSignalBlocker>

namespace PhosphorEngineRuntime {

namespace {
/// The name of the first object of the group that the document has as something else. Empty when there is none.
QString brokenObject(const QJsonObject& root, const QString& group)
{
    const QStringList names = group.split(QLatin1Char('.'));
    QJsonValue entry = root;
    for (qsizetype i = 0; i < names.size(); ++i) {
        entry = entry.toObject().value(names.at(i));
        if (!entry.isObject()) {
            return entry.isUndefined() ? QString() : names.first(i + 1).join(QLatin1Char('.'));
        }
    }
    return {};
}
} // namespace

SettingsStore::SettingsStore(PhosphorConfig::IBackend* backend, PhosphorConfig::Schema schema, SettingsPreview& preview,
                             QObject* parent)
    : PhosphorConfig::Store(backend, std::move(schema), parent)
    , m_backend(backend)
    , m_preview(preview)
{
}

void SettingsStore::write(const QString& group, const QString& key, const QVariant& value)
{
    m_preview.addChanged({group, key}, SettingsPreview::Change::Write);
    if (!m_preview.kept().contains({group, key})) {
        Store::write(group, key, value);
        return;
    }
    const QVariant before = readVariant(group, key);
    removeWrongEntry(group, key);
    Store::write(group, key, value);
    announceDefault(group, key, before);
}

void SettingsStore::reset(const QString& group, const QString& key)
{
    m_preview.addChanged({group, key}, SettingsPreview::Change::Reset);
    if (!m_preview.kept().contains({group, key})) {
        Store::reset(group, key);
        return;
    }
    const QVariant before = readVariant(group, key);
    removeWrongEntry(group, key);
    announceDefault(group, key, before);
}

void SettingsStore::resetWrongEntry(const QString& group, const QString& key)
{
    // Another key can have taken the wrong entry away already.
    m_preview.addChanged({group, key}, SettingsPreview::Change::Reset);
    if (m_preview.kept().contains({group, key})) {
        reset(group, key);
    }
}

bool SettingsStore::importFromJson(const QJsonObject& snapshot)
{
    // The base refuses another version, and then nothing changes.
    const QJsonValue version = snapshot.value(schema().versionKey);
    if (!version.isUndefined() && !(version.isDouble() && version.toInt() == schema().version)) {
        return Store::importFromJson(snapshot);
    }
    for (auto group = schema().groups.cbegin(); group != schema().groups.cend(); ++group) {
        const QJsonObject values = snapshot.value(group.key()).toObject();
        for (const PhosphorConfig::KeyDef& def : *group) {
            if (values.contains(def.key)) {
                m_preview.addChanged({group.key(), def.key}, SettingsPreview::Change::Reset);
            }
        }
    }
    // The base compares with what a wrong entry reads as, and would leave an equal value out. So those go first.
    const QMap<SettingsPreview::Key, QJsonValue> kept = m_preview.kept();
    QMap<SettingsPreview::Key, QVariant> before;
    for (auto it = kept.cbegin(); it != kept.cend(); ++it) {
        const auto& [group, key] = it.key();
        if (snapshot.value(group).toObject().contains(key)) {
            before.insert(it.key(), readVariant(group, key));
            if (m_preview.kept().contains(it.key())) {
                removeWrongEntry(group, key);
            }
        }
    }
    const bool isImported = Store::importFromJson(snapshot);
    for (auto it = before.cbegin(); it != before.cend(); ++it) {
        announceDefault(it.key().first, it.key().second, it.value());
    }
    return isImported;
}

void SettingsStore::removeWrongEntry(const QString& group, const QString& key)
{
    QMap<SettingsPreview::Key, QJsonValue> kept = m_preview.kept();
    auto* const json = dynamic_cast<PhosphorConfig::JsonBackend*>(m_backend);
    const QString broken = json ? brokenObject(json->jsonRootSnapshot(), group) : QString();
    kept.remove({group, key});
    // The other keys below it lose their wrong entry with it. They keep their value.
    QMap<SettingsPreview::Key, QJsonValue> others;
    if (!broken.isEmpty()) {
        for (auto it = kept.begin(); it != kept.end();) {
            const QString& other = it.key().first;
            if (other == broken || other.startsWith(broken + QLatin1Char('.'))) {
                others.insert(it.key(), it.value());
                it = kept.erase(it);
            } else {
                ++it;
            }
        }
    }
    m_preview.setKept(kept);
    if (broken.isEmpty()) {
        m_backend->persistedGroup(group)->deleteKey(key);
        return;
    }
    json->replaceRoot(ConfigMistakeDetail::withEntry(json->jsonRootSnapshot(), broken.split(QLatin1Char('.')),
                                                     QJsonValue(QJsonValue::Undefined)));
    // No value of them moves.
    const QSignalBlocker silent(this);
    for (auto it = others.cbegin(); it != others.cend(); ++it) {
        Store::write(it.key().first, it.key().second, it.value().toVariant());
    }
}

void SettingsStore::announceDefault(const QString& group, const QString& key, const QVariant& before)
{
    if (!m_backend->persistedGroup(group)->hasKey(key) && readVariant(group, key) != before) {
        Q_EMIT changed(group, key);
    }
}

} // namespace PhosphorEngineRuntime
