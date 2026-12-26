// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorConfig/Store.h>

namespace PhosphorEngineRuntime {

class SettingsPreview;

/// The store of the settings. A write of a key whose entry in the file is wrong replaces that entry, and the value from
/// before no longer hides what the store has (SettingsPreview::setKept).
class SettingsStore : public PhosphorConfig::Store
{
public:
    SettingsStore(PhosphorConfig::IBackend* backend, PhosphorConfig::Schema schema, SettingsPreview& preview,
                  QObject* parent);

    // These hide the ones of the base, which are not virtual. So a function that writes takes a SettingsStore. With a
    // reference to the base, the value from before would hide what it writes.
    void write(const QString& group, const QString& key, const QVariant& value);
    void reset(const QString& group, const QString& key);
    bool importFromJson(const QJsonObject& snapshot);
    /// For a setter that writes nothing because the value is the same. A reset also takes a wrong entry away.
    void resetWrongEntry(const QString& group, const QString& key);

private:
    /// Removes the wrong entry of the key, so that the key has its default.
    void removeWrongEntry(const QString& group, const QString& key);
    /// The base tells nothing when a key without an entry gets its default.
    void announceDefault(const QString& group, const QString& key, const QVariant& before);

    PhosphorConfig::IBackend* m_backend;
    SettingsPreview& m_preview;
};

} // namespace PhosphorEngineRuntime
