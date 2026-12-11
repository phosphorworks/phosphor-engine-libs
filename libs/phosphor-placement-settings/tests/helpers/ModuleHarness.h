// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// The `placement` module plugin loaded into a ModuleHost over a fresh
// ApplicationController, as a host loads it. The plugin carries its own copy
// of the library, so a test reads its objects through their properties and
// the phosphor-control types, never through a cast to a type of the library.

#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/ModuleHost.h>

#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariantMap>

#include <functional>
#include <memory>

namespace PhosphorControl {
class PageController;
class StagingDomain;
} // namespace PhosphorControl

namespace PhosphorPlacementSettings::TestHelpers {

/// The path of the built plugin.
QString modulePluginPath();
/// A directory under the build tree for the staged plugin, which allows the
/// loading of a library where /tmp may not. ModuleTestHost copies the plugin
/// there, and the harness puts a hard link to it there.
QString moduleStagingDirectory();

struct ModuleHarness
{
    QTemporaryDir root;
    PhosphorControl::ApplicationController app;
    std::unique_ptr<PhosphorControl::ModuleHost> host;
    /// Whether the module loaded. error says why not.
    bool loaded = false;
    QString error;

    /// Start a host with the module as its primary module and the config
    /// files redirected under the temporary directory, and load the module.
    /// Every harness of a process loads one staged plugin file, as
    /// the hosts of one process load one installed file. @p beforeLoad runs
    /// before the load, with the path that the config file of the module
    /// gets under the redirect.
    explicit ModuleHarness(const std::function<void(const QString& configPath)>& beforeLoad = {});
    ~ModuleHarness();

    /// Set what a host sets at startup and the module reads: the data
    /// subdirectory of the surface packs. The constructor calls it. A test
    /// that changes that setting calls it first, so that a later harness
    /// does not set it again.
    static void applyHostDefaults();

    static QString moduleId();
    /// The scoped id of the local page @p localId.
    static QString scoped(const QString& localId);

    /// The controller bound to the local page @p localId, or null.
    PhosphorControl::PageController* controller(const QString& localId) const;
    /// The `parts` property of that controller.
    QVariantMap parts(const QString& localId) const;
    /// The QML source of the local page @p localId.
    QUrl qmlSource(const QString& localId) const;
    /// The file of the library that the QML source of @p localId serves,
    /// relative to the library directory (`qml/<path>`), or empty for a
    /// source outside the QML module of the library.
    QString qmlFile(const QString& localId) const;
    /// The headless domain of the module whose class is @p className, or
    /// null.
    PhosphorControl::StagingDomain* domain(const char* className) const;
    /// The local ids of the pages that the metadata declares, and of its
    /// groups.
    QStringList declaredPages() const;
    QStringList groups() const;
};

} // namespace PhosphorPlacementSettings::TestHelpers
