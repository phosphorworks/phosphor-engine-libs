// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "helpers/TestHost.h"

#include <PhosphorConfig/Schema.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/DecorationSurfaces.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>
#include <PhosphorEngineRuntime/SettingsSchemaChoices.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRules/RuleAction.h>

namespace PhosphorPlacementSettings::TestHost {

using PhosphorEngineRuntime::ConfigDefaults;

QString appDirectoryName()
{
    return QStringLiteral("phosphor-placement-settings-test");
}

QString renderingGroup()
{
    return QStringLiteral("Rendering");
}

QString gpuKey()
{
    return QStringLiteral("Gpu");
}

QString defaultGpuDevice()
{
    return QStringLiteral("auto");
}

QString consentKey()
{
    return QStringLiteral("ManageHostDesktops");
}

QString rebindShortcutsKey()
{
    return QStringLiteral("RebindHostDesktopShortcuts");
}

QString focusedModeKey()
{
    return QStringLiteral("FocusedMode");
}

QString defaultFocusedMode()
{
    return QStringLiteral("always");
}

QStringList focusedModeOptions()
{
    return {QStringLiteral("always"), QStringLiteral("covered"), QStringLiteral("revealed")};
}

namespace {

void appendTestHostSchema(PhosphorConfig::Schema& schema)
{
    schema.groups[ConfigDefaults::workspacesBehaviorGroup()] += QList<PhosphorConfig::KeyDef>{
        {consentKey(), false, QMetaType::Bool, QStringLiteral("A consent of the test host's user.")},
        {rebindShortcutsKey(), true, QMetaType::Bool, QStringLiteral("A preference of the test host.")},
    };
    schema.groups[ConfigDefaults::animationsGroup()] += QList<PhosphorConfig::KeyDef>{
        {focusedModeKey(), defaultFocusedMode(), QMetaType::QString, QStringLiteral("A token key of the test host."),
         [](const QVariant& v) {
             const QString token = v.toString().toLower().trimmed();
             return QVariant(focusedModeOptions().contains(token) ? token : defaultFocusedMode());
         },
         PhosphorEngineRuntime::tokenChoices(focusedModeOptions())},
    };
    schema.groups[renderingGroup()] = {
        {gpuKey(), defaultGpuDevice(), QMetaType::QString, QStringLiteral("A machine-scoped string of the test host.")},
    };
}

bool isTestHostMachineScopedKey(const QString& group, const QString& key)
{
    return (group == renderingGroup() && key == gpuKey())
        || (group == ConfigDefaults::workspacesBehaviorGroup() && key == consentKey());
}

QList<PhosphorEngineRuntime::HostEnumLabels> testHostEnumLabels()
{
    return {
        {ConfigDefaults::animationsGroup(),
         focusedModeKey(),
         {
             {QStringLiteral("always"), QStringLiteral("On every focus change")},
             {QStringLiteral("covered"), QStringLiteral("When the window was covered")},
             {QStringLiteral("revealed"), QStringLiteral("On the part that was covered")},
         }},
    };
}

const bool s_installed = [] {
    PhosphorPaths::setAppDirectoryName(appDirectoryName());
    PhosphorEngineRuntime::registerDecorationSurfaces();
    PhosphorEngineRuntime::setHostSettingsExtension(
        {&appendTestHostSchema, &isTestHostMachineScopedKey, &testHostEnumLabels});
    PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
    PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
    return true;
}();

} // namespace

} // namespace PhosphorPlacementSettings::TestHost
