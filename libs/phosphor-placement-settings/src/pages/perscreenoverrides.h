// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QHash>
#include <QObject>
#include <QVariantMap>

#include <functional>

namespace PhosphorEngineRuntime {
class Settings;
}

namespace PhosphorPlacementSettings {

/// The per-monitor overrides of one domain of settings, for example the
/// Snapping.ZoneSelector overrides. A per-monitor page gives it to its cards
/// as a part (ConfigPage::parts), beside the shared `scope` part
/// (MonitorScope).
///
/// PerScreenOverrideHelper reads and writes the overrides of the screen in
/// scope, and each page's monitor scope header shows and clears the overrides
/// of one section.
/// A section is the set of overrides that one card shows, for example
/// "position". Each section maps to one has and clear pair of Settings.
///
/// The part does not mark a page dirty. Settings emits the change signal of
/// the domain only when an override changes, and SettingsSession marks the
/// pages dirty from that signal. The part emits changed() from it too.
class PerScreenOverrides : public QObject
{
    Q_OBJECT

public:
    /// The has and clear functions of one section of the domain.
    struct Section
    {
        std::function<bool(const QString&)> has;
        std::function<void(const QString&)> clear;
    };

    /// The functions of one domain.
    struct Access
    {
        /// The overrides of a screen, by override key.
        std::function<QVariantMap(const QString&)> overrides;
        /// Writes one override of a screen. Settings validates the value.
        std::function<void(const QString&, const QString&, const QVariant&)> setOverride;
        /// The sections of the domain, by name.
        QHash<QString, Section> sections;
    };

    explicit PerScreenOverrides(Access access, QObject* parent = nullptr);

    /// The Snapping.ZoneSelector overrides. The sections are "position"
    /// (position and trigger distance), "arrangement" (layout mode, grid
    /// columns and rows) and "size" (size mode and preview size).
    static PerScreenOverrides* zoneSelector(PhosphorEngineRuntime::Settings& settings, QObject* parent);
    /// The Scrolling.ZoneSelector overrides (the strip selector). The sections
    /// are "position" and "size", as for the Snapping zone selector.
    static PerScreenOverrides* scrollingZoneSelector(PhosphorEngineRuntime::Settings& settings, QObject* parent);
    /// The Autotile overrides. The sections are "algorithm" (the algorithm
    /// and its tuning) and "gap" (the gaps of the screen).
    static PerScreenOverrides* autotile(PhosphorEngineRuntime::Settings& settings, QObject* parent);
    /// The Scrolling overrides. The sections are "sizing" (the default width,
    /// height and display of a new column) and "axis" (the strip direction).
    static PerScreenOverrides* scrolling(PhosphorEngineRuntime::Settings& settings, QObject* parent);

    /// The overrides of @p screen, by override key. Empty when it has none.
    Q_INVOKABLE QVariantMap overrides(const QString& screen) const;
    /// Writes the override @p key of @p screen.
    Q_INVOKABLE void setOverride(const QString& screen, const QString& key, const QVariant& value);
    /// Whether @p screen has an override in @p section. False, with a
    /// warning, for an unknown section.
    Q_INVOKABLE bool hasOverrides(const QString& screen, const QString& section) const;
    /// Removes the overrides of @p screen in @p section. An unknown section
    /// is left out with a warning.
    Q_INVOKABLE void clearOverrides(const QString& screen, const QString& section);

Q_SIGNALS:
    /// An override of the domain changed, for any screen.
    void changed();

private:
    const Section* section(const QString& name) const;

    Access m_access;
};

} // namespace PhosphorPlacementSettings
