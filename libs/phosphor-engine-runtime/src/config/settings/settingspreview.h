// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QJsonValue>
#include <QList>
#include <QMap>
#include <QString>
#include <QtClassHelperMacros>

#include <utility>

namespace PhosphorConfig {
class IBackend;
class JsonBackend;
}

namespace PhosphorEngineRuntime {

/// Values that every reader of the settings gets in place of the ones of the
/// file, and that no write puts into the file. There are two kinds:
///   • the values of a preview, which end with it
///   • the kept values, from before a mistake in the file. The wrong entry
///     stays in the file until the user corrects it or changes that setting.
class SettingsPreview
{
public:
    /// Group and key
    using Key = std::pair<QString, QString>;
    /// A write, or a reset or an import of the value. A discard of a part of the value takes only a write back.
    enum class Change {
        Write,
        Reset
    };

    explicit SettingsPreview(PhosphorConfig::IBackend* backend);

    /// While one lives, the readers get the values without the preview: the ones
    /// of the file, and the kept ones for its wrong entries. Code that
    /// compares with the file, or writes what it read, needs it. Send no signal
    /// before it ends, because the listeners read the settings.
    class Pause
    {
    public:
        explicit Pause(SettingsPreview& preview);
        ~Pause();
        Q_DISABLE_COPY_MOVE(Pause)

    private:
        SettingsPreview& m_preview;
    };

    bool isActive() const;
    bool isPaused() const;
    QList<Key> keys() const;
    /// Replaces the values. An empty map ends the preview.
    void setValues(const QMap<Key, QJsonValue>& values);

    /// The values of the keys whose entry in the file is wrong.
    const QMap<Key, QJsonValue>& kept() const;
    void setKept(const QMap<Key, QJsonValue>& kept);

    /// The keys that a caller wrote or reset since the last read or save. A wrong group goes as a whole, so other keys
    /// can lose their wrong entry without a change by the user.
    const QMap<Key, Change>& changed() const;
    void setChanged(const QMap<Key, Change>& changed);
    void addChanged(const Key& key, Change change);

private:
    void apply();

    PhosphorConfig::JsonBackend* m_backend;
    QMap<Key, QJsonValue> m_values;
    QMap<Key, QJsonValue> m_kept;
    QMap<Key, Change> m_changed;
    int m_pauses = 0;
};

} // namespace PhosphorEngineRuntime
