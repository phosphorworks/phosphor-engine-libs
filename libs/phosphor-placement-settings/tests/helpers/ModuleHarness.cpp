// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "helpers/ModuleHarness.h"

#include <PhosphorControl/ModuleMetadata.h>
#include <PhosphorControl/PageController.h>
#include <PhosphorControl/PageRegistry.h>
#include <PhosphorControl/StagingDomain.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRegistry/PluginCatalog.h>
#include <PhosphorSurface/SurfacePackLocation.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>

#include <mutex>

#include <unistd.h>

#ifndef P_MODULE_PLUGIN
#error "P_MODULE_PLUGIN must be defined by tests/CMakeLists.txt"
#endif
#ifndef P_MODULE_STAGING_DIR
#error "P_MODULE_STAGING_DIR must be defined by tests/CMakeLists.txt"
#endif

namespace PhosphorPlacementSettings::TestHelpers {

QString modulePluginPath()
{
    return QStringLiteral(P_MODULE_PLUGIN);
}

QString moduleStagingDirectory()
{
    QDir().mkpath(QStringLiteral(P_MODULE_STAGING_DIR));
    return QStringLiteral(P_MODULE_STAGING_DIR);
}

namespace {

QString stagingTemplate(const QString& name)
{
    return moduleStagingDirectory() + QLatin1Char('/') + name + QLatin1Char('-')
        + QString::number(QCoreApplication::applicationPid()) + QStringLiteral("-XXXXXX");
}

/// The directory of the one staged plugin of this process, or
/// empty with @p error set.
QString stagedModules(QString* error)
{
    static QTemporaryDir staging(stagingTemplate(QStringLiteral("modules")));
    static const QString modules = [] {
        if (!staging.isValid()) {
            return QString();
        }
        const QString directory = staging.filePath(QStringLiteral("control"));
        const QString plugin = directory + QStringLiteral("/placement.so");
        if (!QDir().mkpath(directory)) {
            return QString();
        }
        // A hard link where the file system allows one, since the plugin is
        // large and each test process stages it. The plugin catalog does not
        // load through a symbolic link. Else a copy.
        if (::link(QFile::encodeName(modulePluginPath()).constData(), QFile::encodeName(plugin).constData()) != 0
            && !QFile::copy(modulePluginPath(), plugin)) {
            return QString();
        }
        return directory;
    }();
    if (modules.isEmpty()) {
        *error = QStringLiteral("cannot stage %1 under %2").arg(modulePluginPath(), moduleStagingDirectory());
    }
    return modules;
}

} // namespace

void ModuleHarness::applyHostDefaults()
{
    // Once for the process, as a host does it, so a test can clear it after
    // this call. Not in a static initializer, so that it runs after
    // QCoreApplication exists.
    static std::once_flag s_hostDefaults;
    std::call_once(s_hostDefaults, [] {
        PhosphorSurfaceShaders::setSurfacePackDataSubdir(
            PhosphorPaths::commonDataSubdir(QStringLiteral("shaders/surface")));
    });
}

ModuleHarness::ModuleHarness(const std::function<void(const QString& configPath)>& beforeLoad)
    : root(stagingTemplate(QStringLiteral("harness")))
{
    applyHostDefaults();
    if (!root.isValid()) {
        error =
            QStringLiteral("cannot make a directory under %1: %2").arg(moduleStagingDirectory(), root.errorString());
        return;
    }
    const QString modules = stagedModules(&error);
    if (modules.isEmpty()) {
        return;
    }
    const QString redirect = root.filePath(QStringLiteral("config"));

    host = std::make_unique<PhosphorControl::ModuleHost>(&app);
    host->setSearchPaths({{modules, PhosphorRegistry::PluginOrigin::Development}});
    host->setSentinelPath(root.filePath(QStringLiteral("control-loading")));
    host->setConfigRedirect(redirect);
    host->setLiveReload(false);
    host->setLocale(QLocale::c());
    host->setPrimaryModule(moduleId());
    host->start();

    if (beforeLoad) {
        // The host hands the module <redirect>/<absolute path of the file>.
        const QString configPath =
            redirect + QFileInfo(PhosphorEngineRuntime::ConfigDefaults::configFilePath()).absoluteFilePath();
        QDir().mkpath(QFileInfo(configPath).absolutePath());
        beforeLoad(configPath);
    }

    loaded = host->loadModule(moduleId(), &error);
}

ModuleHarness::~ModuleHarness() = default;

QString ModuleHarness::moduleId()
{
    return QStringLiteral("placement");
}

QString ModuleHarness::scoped(const QString& localId)
{
    return moduleId() + QLatin1Char(':') + localId;
}

PhosphorControl::PageController* ModuleHarness::controller(const QString& localId) const
{
    return app.registry()->controller(scoped(localId));
}

QVariantMap ModuleHarness::parts(const QString& localId) const
{
    const PhosphorControl::PageController* page = controller(localId);
    return page != nullptr ? page->property("parts").toMap() : QVariantMap();
}

QUrl ModuleHarness::qmlSource(const QString& localId) const
{
    return app.registry()->entry(scoped(localId)).qmlSource;
}

QString ModuleHarness::qmlFile(const QString& localId) const
{
    const QString source = qmlSource(localId).toString();
    const QString prefix = QStringLiteral("qrc:/qt/qml/org/phosphor/placementsettings/");
    return source.startsWith(prefix) ? source.mid(prefix.size()) : QString();
}

PhosphorControl::StagingDomain* ModuleHarness::domain(const char* className) const
{
    if (!host) {
        return nullptr;
    }
    for (PhosphorControl::StagingDomain* candidate : host->moduleDomains(moduleId())) {
        if (candidate != nullptr && qstrcmp(candidate->metaObject()->className(), className) == 0) {
            return candidate;
        }
    }
    return nullptr;
}

QStringList ModuleHarness::declaredPages() const
{
    QStringList ids;
    if (host) {
        if (const auto metadata = host->metadata(moduleId())) {
            for (const PhosphorControl::ModulePageMetadata& page : metadata->pages) {
                ids.append(page.id);
            }
        }
    }
    return ids;
}

QStringList ModuleHarness::groups() const
{
    QStringList ids;
    if (host) {
        if (const auto metadata = host->metadata(moduleId())) {
            for (const PhosphorControl::ModulePageMetadata& page : metadata->pages) {
                if (page.group) {
                    ids.append(page.id);
                }
            }
        }
    }
    return ids;
}

} // namespace PhosphorPlacementSettings::TestHelpers
