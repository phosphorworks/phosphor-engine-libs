// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "placementsettingsnamespace.h"

#include <QObject>
#include <QString>
#include <QVariantList>

namespace PhosphorEngineRuntime {
class ISettings;
} // namespace PhosphorEngineRuntime

namespace PhosphorPlacementSettings {

/// QML-facing binding editor for the Gestures settings page.
/// Reads and writes ISettings::gesturesBindings() and exposes whether any
/// bound 3-finger or 4-finger swipe overlaps default KWin gestures.
class GestureBindingsPart : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool hasKwinConflict READ hasKwinConflict NOTIFY bindingsChanged)
    Q_PROPERTY(int revision READ revision NOTIFY bindingsChanged)

public:
    explicit GestureBindingsPart(ISettings& settings, QObject* parent = nullptr);

    bool hasKwinConflict() const;
    int revision() const noexcept
    {
        return m_revision;
    }

    /// Returns the action token bound to (@p mode, @p type, @p fingers, @p direction),
    /// or "none" when unbound.
    Q_INVOKABLE QString actionFor(const QString& mode, const QString& type, int fingers,
                                  const QString& direction) const;

    /// Replaces the binding for (@p mode, @p type, @p fingers, @p direction).
    /// Passing "none" removes the binding.
    Q_INVOKABLE void setActionFor(const QString& mode, const QString& type, int fingers, const QString& direction,
                                  const QString& action);

    /// Restores the default touchpad gesture binding table.
    Q_INVOKABLE void resetBindingsToDefaults();

Q_SIGNALS:
    void bindingsChanged();

private:
    ISettings* m_settings = nullptr;
    int m_revision = 0;
};

} // namespace PhosphorPlacementSettings
