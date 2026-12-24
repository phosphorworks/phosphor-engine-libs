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
/// file, and that no write puts into the file.
class SettingsPreview
{
public:
    /// Group and key
    using Key = std::pair<QString, QString>;

    explicit SettingsPreview(PhosphorConfig::IBackend* backend);

    /// While one lives, the readers get the values of the file. Code that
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

private:
    void apply();

    PhosphorConfig::JsonBackend* m_backend;
    QMap<Key, QJsonValue> m_values;
    int m_pauses = 0;
};

} // namespace PhosphorEngineRuntime
