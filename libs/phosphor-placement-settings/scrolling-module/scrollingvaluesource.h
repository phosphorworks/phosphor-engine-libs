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

namespace PhosphorPlacementScrolling {

/// ConfigValueSource backed by the shared PhosphorEngineRuntime::Settings of
/// PlacementControlSession. Routes cross-key scrolling setters (default column
/// width kind/value and tab indicator style) through Settings' hand-written
/// setters so dependent keys stay consistent.
class ScrollingValueSource : public PhosphorControl::ConfigValueSource
{
    Q_OBJECT

public:
    ScrollingValueSource(PhosphorEngineRuntime::Settings& settings,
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

} // namespace PhosphorPlacementScrolling
