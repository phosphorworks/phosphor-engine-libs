// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Several settings as one change: all of them or none, in the files
// (changeTogether) or only until the end of a preview.

#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/ConfigMistakes.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/ConfigLogging.h>
#include "config/configmistakes_p.h"
#include "config/settings/settingspreview.h"
#include "config/settings/settingsstore.h"

#include <PhosphorConfig/JsonBackend.h>
#include <PhosphorFsLoader/FileLock.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleStore.h>

#include <QSignalBlocker>

#include <algorithm>
#include <chrono>

namespace PhosphorEngineRuntime {

namespace {
/// A map or a list has readers that change a part of it and write it back.
bool canPreview(const QVariant& value)
{
    switch (value.typeId()) {
    case QMetaType::Bool:
    case QMetaType::Int:
    case QMetaType::Double:
    case QMetaType::QString:
        return true;
    default:
        return false;
    }
}
} // namespace

Settings::ChangeResult Settings::changeTogether(const std::function<bool()>& change,
                                                const std::function<bool()>& changeLists, const ConfigKeyList& keys)
{
    auto* const json = dynamic_cast<PhosphorConfig::JsonBackend*>(m_configBackend);
    if (!json || isScreenRenaming()) {
        return ChangeResult::NotWritten;
    }
    // A change of another program comes first, with its own signals.
    reloadPreservingLocalEdits();
    if (configUnreadable()) {
        return ChangeResult::NotWritten;
    }

    const AnnouncedState before = captureAnnouncedState(true);
    // The rules in memory are not the ones of a file that nothing could read.
    if (m_ruleStore->loadFailed()) {
        m_ruleStore->load();
    }

    const QJsonObject root = json->jsonRootSnapshot();
    const QMap<SettingsPreview::Key, QJsonValue> kept = m_preview->kept();
    const auto changed = m_preview->changed();
    const bool wasDirty = json->isDirty();
    const QList<PhosphorRules::Rule> rules = m_ruleStore->ruleSet().rules();
    ChangeResult result = ChangeResult::Done;
    {
        const QSignalBlocker silent(this);
        const SettingsPreview::Pause pause(*m_preview);
        const QHash<QString, QVariantMap> valuesBefore = m_preview->isActive() ? schemaValues() : m_baseline;
        // The same content, now as an unsaved one: a setter reads the file
        // again before its write as long as there is none.
        json->replaceRoot(root);
        if (!change()) {
            result = ChangeResult::Refused;
        } else if (!changeLists() || !save()) {
            result = ChangeResult::NotWritten;
        }
        if (result != ChangeResult::Done) {
            json->replaceRoot(root);
            m_preview->setKept(kept);
            m_preview->setChanged(changed);
            if (!wasDirty) {
                json->clearDirty();
            }
        } else if (m_preview->isActive()) {
            const QHash<QString, QVariantMap> valuesNow = schemaValues();
            const QList<SettingsPreview::Key> previewed = m_preview->keys();
            const bool isMoved = std::any_of(previewed.cbegin(), previewed.cend(), [&](const auto& key) {
                return keys.contains(ConfigKey(key.first, key.second))
                    || valuesNow.value(key.first).value(key.second) != valuesBefore.value(key.first).value(key.second);
            });
            if (isMoved) {
                m_preview->setValues({});
            }
        }
    }
    // After the settings, because its listeners read them.
    if (result == ChangeResult::NotWritten && m_ruleStore->ruleSet().rules() != rules) {
        // Half a change is worse than a wait.
        const PhosphorFsLoader::FileLock::ScopedTimeout longWait{
            std::chrono::milliseconds(PhosphorFsLoader::FileLock::DefaultTimeoutMs)};
        if (!m_ruleStore->commitAllRules(rules)) {
            qCWarning(lcConfig) << "changeTogether: failed to put the rules back";
        }
    }
    announceMoved(before);
    announceConfigUnreadableIfMoved();
    return result;
}

bool Settings::preview(const std::function<bool()>& change)
{
    auto* const json = dynamic_cast<PhosphorConfig::JsonBackend*>(m_configBackend);
    if (!json) {
        return false;
    }
    const AnnouncedState before = captureAnnouncedState(false);
    QMap<SettingsPreview::Key, QJsonValue> values;
    bool isGood = false;
    {
        const QSignalBlocker silent(this);
        const SettingsPreview::Pause pause(*m_preview);
        const QJsonObject root = json->jsonRootSnapshot();
        const QMap<SettingsPreview::Key, QJsonValue> kept = m_preview->kept();
        const auto changed = m_preview->changed();
        const bool wasDirty = json->isDirty();
        const QHash<QString, QVariantMap> valuesBefore = schemaValues();
        // The setters run, and what they changed is the preview. So a value
        // that one of them derives from another is part of it.
        json->replaceRoot(root);
        isGood = change();
        const QHash<QString, QVariantMap> valuesNow = schemaValues();
        for (auto group = valuesNow.cbegin(); group != valuesNow.cend(); ++group) {
            const QVariantMap groupBefore = valuesBefore.value(group.key());
            for (auto it = group->cbegin(); it != group->cend(); ++it) {
                if (it.value() != groupBefore.value(it.key())) {
                    isGood = isGood && canPreview(it.value());
                    values.insert({group.key(), it.key()}, QJsonValue::fromVariant(it.value()));
                }
            }
        }
        json->replaceRoot(root);
        m_preview->setKept(kept);
        m_preview->setChanged(changed);
        if (!wasDirty) {
            json->clearDirty();
        }
    }
    if (isGood) {
        m_preview->setValues(values);
        announceMoved(before);
    }
    return isGood;
}

void Settings::endPreview()
{
    // A setter in changeTogether() or preview() can come here. Those two decide.
    if (hasPreview() && !m_preview->isPaused()) {
        const AnnouncedState before = captureAnnouncedState(false);
        m_preview->setValues({});
        announceMoved(before);
    }
}

bool Settings::hasPreview() const
{
    return m_preview->isActive();
}

void Settings::readDefaults(const std::function<void()>& read)
{
    auto* const json = dynamic_cast<PhosphorConfig::JsonBackend*>(m_configBackend);
    if (!json) {
        return;
    }
    const QSignalBlocker silent(this);
    const SettingsPreview::Pause pause(*m_preview);
    const QJsonObject root = json->jsonRootSnapshot();
    const QMap<SettingsPreview::Key, QJsonValue> kept = m_preview->kept();
    const bool wasDirty = json->isDirty();
    json->replaceRoot({});
    m_preview->setKept({});
    read();
    json->replaceRoot(root);
    m_preview->setKept(kept);
    if (!wasDirty) {
        json->clearDirty();
    }
}

QList<Settings::EntryMistake> Settings::wrongFileEntries(const QJsonObject& content) const
{
    // The entries of an older version are correct in that version. The migration converts them.
    if (configWaitsForConversion()
        || content.value(ConfigDefaults::versionKey()).toInt(configSchemaVersion()) < configSchemaVersion()) {
        return {};
    }
    QList<EntryMistake> entries;
    for (const ConfigMistake& mistake : configMistakes(m_store->schema(), content)) {
        entries.append({mistake.path, mistake.reason});
    }
    for (const ScreenMistake& mistake : perScreenMistakes(content) + virtualScreenMistakes(content, splitScreens())) {
        entries.append({mistake.path, mistake.reason, mistake.entry.isObject()});
    }
    return entries;
}

QStringList Settings::fileMistakes(const QJsonObject& content) const
{
    QStringList reasons;
    for (const EntryMistake& entry : wrongFileEntries(content)) {
        reasons.append(entry.reason);
    }
    return reasons;
}

QJsonObject Settings::withoutFileMistakes(const PhosphorConfig::Schema& schema, QJsonObject content)
{
    content = withoutConfigMistakes(schema, std::move(content));
    for (const ScreenMistake& mistake : perScreenMistakes(content) + virtualScreenMistakes(content, {})) {
        if (mistake.isObjectExpected && !mistake.entry.isObject()) {
            continue;
        }
        // A wrong split can also hold the good ones of other screens. Its entry does not have those.
        const QJsonObject wrong = mistake.entry.toObject();
        for (auto part = wrong.constBegin(); part != wrong.constEnd(); ++part) {
            content = ConfigMistakeDetail::withEntry(std::move(content), QStringList(mistake.path) << part.key(),
                                                     QJsonValue::Undefined);
        }
        if (wrong.isEmpty() || ConfigMistakeDetail::entryAt(content, mistake.path).toObject().isEmpty()) {
            content = ConfigMistakeDetail::withEntry(std::move(content), mistake.path, mistake.corrected);
        }
    }
    return content;
}

QJsonObject Settings::takeOwnFileContent()
{
    return std::exchange(m_ownFileContent, {});
}

const Settings::ReadFile& Settings::lastReadFile() const
{
    return m_readFile;
}

} // namespace PhosphorEngineRuntime
