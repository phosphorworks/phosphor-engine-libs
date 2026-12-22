// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "helpers/TestHost.h"

#include <PhosphorConfig/Schema.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/DecorationSurfaces.h>
#include <PhosphorEngineRuntime/PlacementSettingsHost.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>
#include <PhosphorEngineRuntime/SettingsSchemaChoices.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRules/RuleAction.h>

#include <QList>
#include <QPointer>

#include <functional>
#include <memory>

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

QString layoutImportSourceId()
{
    return QStringLiteral("test-format");
}

int configImportCount()
{
    return 2;
}

QString fileImportLayoutId()
{
    return QStringLiteral("{00000000-0000-0000-0000-00000000f11e}");
}

namespace {

QString s_lastImportedFile;
bool s_layoutImportConfigAvailable = false;
#ifndef PLACEMENT_TEST_HOST_NO_WORKSPACES
// Only the host with dynamic workspaces reads it.
bool s_externalWorkspacesPrerequisite = true;
#endif
MoveLatticeCalls s_moveLatticeCalls;
QList<QPointer<QObject>> s_createdSettings;

class TestMoveLattice : public PhosphorEngineRuntime::IMoveLattice
{
public:
    void reset(const QRectF&, const QPointF& grip) override
    {
        ++s_moveLatticeCalls.resets;
        s_moveLatticeCalls.lastGrip = grip;
    }
    QVector<QVector2D> step(const QRectF&, qreal deltaMs) override
    {
        ++s_moveLatticeCalls.steps;
        s_moveLatticeCalls.lastDeltaMs = deltaMs;
        QVector<QVector2D> offsets;
        for (int i = 0; i < 16; ++i) {
            offsets.append(QVector2D(float(i), float(-i)));
        }
        return offsets;
    }
};
QList<QPointer<QObject>> s_prerequisiteContexts;
QList<std::function<void()>> s_prerequisiteCallbacks;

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

#ifndef PLACEMENT_TEST_HOST_NO_WORKSPACES
bool testHostWorkspacesPrerequisiteMet(const PhosphorEngineRuntime::Settings& settings)
{
    return s_externalWorkspacesPrerequisite
        && settings.hostValue(ConfigDefaults::workspacesBehaviorGroup(), consentKey()).toBool();
}

void watchTestHostWorkspacesPrerequisite(QObject* context, std::function<void()> changed)
{
    for (int i = s_prerequisiteContexts.size() - 1; i >= 0; --i) {
        if (!s_prerequisiteContexts.at(i)) {
            s_prerequisiteContexts.removeAt(i);
            s_prerequisiteCallbacks.removeAt(i);
        }
    }
    s_prerequisiteContexts.append(QPointer<QObject>(context));
    s_prerequisiteCallbacks.append(std::move(changed));
}
#endif

PhosphorEngineRuntime::PlacementSettingsHost testPlacementSettingsHost()
{
    PhosphorEngineRuntime::PlacementSettingsHost host;
    host.createMoveLattice = []() -> std::unique_ptr<PhosphorEngineRuntime::IMoveLattice> {
        ++s_moveLatticeCalls.created;
        return std::make_unique<TestMoveLattice>();
    };
#ifndef PLACEMENT_TEST_HOST_NO_WORKSPACES
    host.supportsDynamicWorkspaces = true;
    host.workspacesPrerequisiteMet = &testHostWorkspacesPrerequisiteMet;
    host.watchWorkspacesPrerequisite = &watchTestHostWorkspacesPrerequisite;
#else
    // This host stands for a compositor with its own window decorations too.
    host.appliesWindowAppearance = false;
#endif
    PhosphorEngineRuntime::LayoutImportSource source;
    source.id = layoutImportSourceId();
    source.importLabel = QStringLiteral("Import from the test format");
    source.fileLabel = QStringLiteral("Import a test format file");
    source.fileDialogTitle = QStringLiteral("Import a test format file");
    source.fileNameFilters = {QStringLiteral("JSON files (*.json)")};
    source.configAvailable = [] {
        return s_layoutImportConfigAvailable;
    };
    source.importConfig = [] {
        return PhosphorEngineRuntime::LayoutImportResult{configImportCount(), QStringLiteral("Imported two layouts."),
                                                         QString()};
    };
    source.importFile = [](const QString& path) {
        s_lastImportedFile = path;
        return PhosphorEngineRuntime::LayoutImportResult{1, QStringLiteral("Imported one layout."),
                                                         fileImportLayoutId()};
    };
    host.layoutImportSources = {source};
    host.settingsCreated = [](PhosphorEngineRuntime::Settings& settings) {
        s_createdSettings.append(QPointer<QObject>(&settings));
    };
    return host;
}

const bool s_installed = [] {
    PhosphorPaths::setAppDirectoryName(appDirectoryName());
    PhosphorEngineRuntime::registerDecorationSurfaces();
    PhosphorEngineRuntime::setHostSettingsExtension(
        {&appendTestHostSchema, &isTestHostMachineScopedKey, &testHostEnumLabels});
    PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
    PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
    PhosphorEngineRuntime::setPlacementSettingsHost(testPlacementSettingsHost());
    return true;
}();

} // namespace

QString lastImportedFile()
{
    return s_lastImportedFile;
}

void setLayoutImportConfigAvailable(bool available)
{
    s_layoutImportConfigAvailable = available;
}

MoveLatticeCalls moveLatticeCalls()
{
    return s_moveLatticeCalls;
}

void clearMoveLatticeCalls()
{
    s_moveLatticeCalls = {};
}

QList<QPointer<QObject>> createdSettings()
{
    return s_createdSettings;
}

void clearCreatedSettings()
{
    s_createdSettings.clear();
}

void setExternalWorkspacesPrerequisite(bool met)
{
#ifndef PLACEMENT_TEST_HOST_NO_WORKSPACES
    s_externalWorkspacesPrerequisite = met;
#else
    Q_UNUSED(met)
#endif
}

void announceWorkspacesPrerequisiteChange()
{
    for (int i = 0; i < s_prerequisiteCallbacks.size(); ++i) {
        if (s_prerequisiteContexts.at(i)) {
            s_prerequisiteCallbacks.at(i)();
        }
    }
}

} // namespace PhosphorPlacementSettings::TestHost
