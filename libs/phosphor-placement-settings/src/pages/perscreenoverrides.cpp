// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "perscreenoverrides.h"
#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/ConfigLogging.h>
#include <PhosphorEngineRuntime/Settings.h>

#include <utility>

namespace PhosphorPlacementSettings {

namespace {

using Has = bool (Settings::*)(const QString&) const;
using Clear = void (Settings::*)(const QString&);

PerScreenOverrides::Section settingsSection(Settings& settings, Has has, Clear clear)
{
    return {[&settings, has](const QString& screen) {
                return (settings.*has)(screen);
            },
            [&settings, clear](const QString& screen) {
                (settings.*clear)(screen);
            }};
}

} // namespace

PerScreenOverrides::PerScreenOverrides(Access access, QObject* parent)
    : QObject(parent)
    , m_access(std::move(access))
{
}

PerScreenOverrides* PerScreenOverrides::zoneSelector(Settings& settings, QObject* parent)
{
    auto* part =
        new PerScreenOverrides({[&settings](const QString& screen) {
                                    return settings.getPerScreenZoneSelectorSettings(screen);
                                },
                                [&settings](const QString& screen, const QString& key, const QVariant& value) {
                                    settings.setPerScreenZoneSelectorSetting(screen, key, value);
                                },
                                {
                                    {QStringLiteral("position"),
                                     settingsSection(settings, &Settings::hasPerScreenZoneSelectorPositionSettings,
                                                     &Settings::clearPerScreenZoneSelectorPositionSettings)},
                                    {QStringLiteral("arrangement"),
                                     settingsSection(settings, &Settings::hasPerScreenZoneSelectorArrangementSettings,
                                                     &Settings::clearPerScreenZoneSelectorArrangementSettings)},
                                    {QStringLiteral("size"),
                                     settingsSection(settings, &Settings::hasPerScreenZoneSelectorSizeSettings,
                                                     &Settings::clearPerScreenZoneSelectorSizeSettings)},
                                }},
                               parent);
    connect(&settings, &Settings::perScreenZoneSelectorSettingsChanged, part, &PerScreenOverrides::changed);
    return part;
}

PerScreenOverrides* PerScreenOverrides::scrollingZoneSelector(Settings& settings, QObject* parent)
{
    auto* part = new PerScreenOverrides(
        {[&settings](const QString& screen) {
             return settings.getPerScreenScrollingZoneSelectorSettings(screen);
         },
         [&settings](const QString& screen, const QString& key, const QVariant& value) {
             settings.setPerScreenScrollingZoneSelectorSetting(screen, key, value);
         },
         {
             {QStringLiteral("position"),
              settingsSection(settings, &Settings::hasPerScreenScrollingZoneSelectorPositionSettings,
                              &Settings::clearPerScreenScrollingZoneSelectorPositionSettings)},
             {QStringLiteral("size"),
              settingsSection(settings, &Settings::hasPerScreenScrollingZoneSelectorSizeSettings,
                              &Settings::clearPerScreenScrollingZoneSelectorSizeSettings)},
         }},
        parent);
    connect(&settings, &Settings::perScreenScrollingZoneSelectorSettingsChanged, part, &PerScreenOverrides::changed);
    return part;
}

PerScreenOverrides* PerScreenOverrides::autotile(Settings& settings, QObject* parent)
{
    auto* part = new PerScreenOverrides(
        {[&settings](const QString& screen) {
             return settings.getPerScreenAutotileSettings(screen);
         },
         [&settings](const QString& screen, const QString& key, const QVariant& value) {
             settings.setPerScreenAutotileSetting(screen, key, value);
         },
         {
             {QStringLiteral("algorithm"),
              settingsSection(settings, &Settings::hasPerScreenAutotileAlgorithmSettings,
                              &Settings::clearPerScreenAutotileAlgorithmSettings)},
             {QStringLiteral("gap"),
              settingsSection(settings, &Settings::hasPerScreenGapOverride, &Settings::clearPerScreenGapOverride)},
         }},
        parent);
    connect(&settings, &Settings::perScreenAutotileSettingsChanged, part, &PerScreenOverrides::changed);
    return part;
}

PerScreenOverrides* PerScreenOverrides::scrolling(Settings& settings, QObject* parent)
{
    auto* part = new PerScreenOverrides({[&settings](const QString& screen) {
                                             return settings.getPerScreenScrollingSettings(screen);
                                         },
                                         [&settings](const QString& screen, const QString& key, const QVariant& value) {
                                             settings.setPerScreenScrollingSetting(screen, key, value);
                                         },
                                         {
                                             {QStringLiteral("sizing"),
                                              settingsSection(settings, &Settings::hasPerScreenScrollingSizingSettings,
                                                              &Settings::clearPerScreenScrollingSizingSettings)},
                                             {QStringLiteral("axis"),
                                              settingsSection(settings, &Settings::hasPerScreenScrollingAxisSettings,
                                                              &Settings::clearPerScreenScrollingAxisSettings)},
                                         }},
                                        parent);
    connect(&settings, &Settings::perScreenScrollingSettingsChanged, part, &PerScreenOverrides::changed);
    return part;
}

QVariantMap PerScreenOverrides::overrides(const QString& screen) const
{
    return m_access.overrides(screen);
}

void PerScreenOverrides::setOverride(const QString& screen, const QString& key, const QVariant& value)
{
    m_access.setOverride(screen, key, value);
}

bool PerScreenOverrides::hasOverrides(const QString& screen, const QString& section) const
{
    const Section* found = this->section(section);
    return found && found->has(screen);
}

void PerScreenOverrides::clearOverrides(const QString& screen, const QString& section)
{
    if (const Section* found = this->section(section)) {
        found->clear(screen);
    }
}

const PerScreenOverrides::Section* PerScreenOverrides::section(const QString& name) const
{
    const auto it = m_access.sections.constFind(name);
    if (it == m_access.sections.constEnd()) {
        qCWarning(lcConfig) << "PerScreenOverrides: no section" << name;
        return nullptr;
    }
    return &it.value();
}

} // namespace PhosphorPlacementSettings
