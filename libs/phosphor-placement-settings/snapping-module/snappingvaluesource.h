// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/ConfigValueSource.h>

namespace PhosphorEngineRuntime {
class Settings;
} // namespace PhosphorEngineRuntime

namespace PhosphorPlacementControlCore {
class PlacementControlSession;
} // namespace PhosphorPlacementControlCore

namespace PhosphorPlacementSnapping {

/// ConfigValueSource backed by the shared PhosphorEngineRuntime::Settings of
/// PlacementControlSession. Commits write through Settings::save() and notify
/// sibling modules via PlacementControlSession::notifySettingsBaselineChanged().
class SnappingValueSource : public PhosphorControl::ConfigValueSource
{
    Q_OBJECT

public:
    SnappingValueSource(PhosphorEngineRuntime::Settings& settings,
                        PhosphorPlacementControlCore::PlacementControlSession* session, QObject* parent = nullptr);

    const PhosphorConfig::KeyDef* keyDef(const QString& group, const QString& key) const override;
    QVariant value(const QString& group, const QString& key) const override;
    void setValue(const QString& group, const QString& key, const QVariant& value) override;
    bool isModified(const QString& group, const QString& key) const override;
    bool commit() override;
    void discard(const PhosphorControl::ConfigKeyList& keys) override;
    void reset(const PhosphorControl::ConfigKeyList& keys) override;

private:
    PhosphorEngineRuntime::Settings& m_settings;
    PhosphorPlacementControlCore::PlacementControlSession* m_session = nullptr;
};

} // namespace PhosphorPlacementSnapping
