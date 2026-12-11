// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/ConfigPageController.h>

#include <QVariantList>
#include <QVariantMap>

namespace PhosphorPlacementSettings {

/// A page of the settings app whose settings are data (pagedata.h).
///
/// The app stages the whole config file in one domain, SettingsStagingDomain,
/// and keeps the dirty mark, Reset and Discard of each page in
/// SettingsSession, from the same data (pageOwnedConfigKeys). So this page
/// reports clean to the framework, as every page of the app does, and its
/// apply and discard only answer. The values, the schema data and the
/// section resets are those of ConfigPageController.
///
/// Two things are added for the pages of this app:
/// - options(anchor): the options of the picker of a setting with choices.
/// - parts: the page logic that is not config, by name. The page reads it as
///   `controller.parts.<name>`. A part is an object (for example FontStyles)
///   or a value (for example the scrollingConstants() map).
class ConfigPage : public PhosphorControl::ConfigPageController
{
    Q_OBJECT

    /// The page logic that is not config, by name. Set at construction.
    Q_PROPERTY(QVariantMap parts READ parts CONSTANT)

public:
    ConfigPage(const QString& id, PhosphorControl::ConfigValueSource& source,
               const QList<PhosphorControl::ConfigEntry>& entries, QObject* parent = nullptr);
    ConfigPage(const QString& id, PhosphorControl::ConfigValueSource& source,
               const QList<PhosphorControl::ConfigEntry>& entries, const QVariantMap& parts, QObject* parent = nullptr);

    QVariantMap parts() const;

    /// The options of the picker of the setting at @p anchor, as
    /// `[{ text, value }, ...]`: a WideComboBox model with textRole "text"
    /// and valueRole "value". See choiceOptions(). An empty list, with a
    /// warning, for an unknown anchor or a key with no choices.
    Q_INVOKABLE QVariantList options(const QString& anchor) const;

    bool isDirty() const override;
    void apply() override;
    void discard() override;
    void resetToDefaults() override;

private:
    QVariantMap m_parts;
};

} // namespace PhosphorPlacementSettings
