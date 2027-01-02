// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end host discovery tests for the `placement` control module plugin in
// a neutral host process (no TestHost static initializer linked). Verifies:
//   - No host descriptor installed -> zero pages bound, all pages omitted, zero warnings.
//   - Neutral process discovers a host descriptor via HostDirectory and reads/writes
//     that host's config path rather than the process's own config directory.
//   - Multi-host resolution: running IPC host wins over XDG_CURRENT_DESKTOP, and
//     current desktop decides when no host runs.
//   - Legacy explicit PlacementSettingsHost fallback and capability propagation.
//   - placement.so carries the public-header ABI digest from PhosphorLibs and
//     PhosphorEngineLibs and matches loadedRepositories().

#include <PhosphorConfig/HostDirectory.h>
#include <PhosphorConfig/IBackend.h>
#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/ConfigPageController.h>
#include <PhosphorControl/ModuleHost.h>
#include <PhosphorControl/ModuleMetadata.h>
#include <PhosphorControl/Notice.h>
#include <PhosphorControl/PageController.h>
#include <PhosphorControl/PageRegistry.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/PlacementSettingsHost.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorIpc/IpcRouter.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorRegistry/AbiStamp.h>
#include <PhosphorRegistry/PluginCatalog.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorSurface/SurfacePackLocation.h>
#include <PhosphorZoneRendering/OverlayPackLocation.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QPluginLoader>
#include <QQmlPropertyMap>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <memory>
#include <optional>

#include <unistd.h>

#ifndef P_MODULE_PLUGIN
#error "P_MODULE_PLUGIN must be defined by tests/CMakeLists.txt"
#endif
#ifndef P_MODULE_STAGING_DIR
#error "P_MODULE_STAGING_DIR must be defined by tests/CMakeLists.txt"
#endif

namespace {

QString modulePluginPath()
{
    return QStringLiteral(P_MODULE_PLUGIN);
}

QString moduleStagingDirectory()
{
    QDir().mkpath(QStringLiteral(P_MODULE_STAGING_DIR));
    return QStringLiteral(P_MODULE_STAGING_DIR);
}

QString stagingTemplate(const QString& name)
{
    return moduleStagingDirectory() + QLatin1Char('/') + name + QLatin1Char('-')
        + QString::number(QCoreApplication::applicationPid()) + QStringLiteral("-XXXXXX");
}

QString stagedModules(QString* error)
{
    static QTemporaryDir staging(stagingTemplate(QStringLiteral("host-discovery-modules")));
    static const QString modules = [] {
        if (!staging.isValid()) {
            return QString();
        }
        const QString directory = staging.filePath(QStringLiteral("control"));
        const QString plugin = directory + QStringLiteral("/placement.so");
        if (!QDir().mkpath(directory)) {
            return QString();
        }
        if (::link(QFile::encodeName(modulePluginPath()).constData(), QFile::encodeName(plugin).constData()) != 0
            && !QFile::copy(modulePluginPath(), plugin)) {
            return QString();
        }
        return directory;
    }();
    if (modules.isEmpty() && error != nullptr) {
        *error = QStringLiteral("cannot stage %1 under %2").arg(modulePluginPath(), moduleStagingDirectory());
    }
    return modules;
}

class ScopedEnvVar
{
public:
    explicit ScopedEnvVar(const char* name)
        : m_name(name)
        , m_wasSet(qEnvironmentVariableIsSet(name))
        , m_saved(qgetenv(name))
    {
    }
    ScopedEnvVar(const char* name, const QByteArray& value)
        : ScopedEnvVar(name)
    {
        qputenv(m_name, value);
    }
    ~ScopedEnvVar()
    {
        if (m_wasSet) {
            qputenv(m_name, m_saved);
        } else {
            qunsetenv(m_name);
        }
    }
    void set(const QByteArray& value)
    {
        qputenv(m_name, value);
    }
    void unset()
    {
        qunsetenv(m_name);
    }
    ScopedEnvVar(const ScopedEnvVar&) = delete;
    ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;

private:
    const char* m_name;
    bool m_wasSet = false;
    QByteArray m_saved;
};

struct IsolatedSessionEnv
{
    QTemporaryDir root;
    ScopedEnvVar configHome{"XDG_CONFIG_HOME"};
    ScopedEnvVar dataHome{"XDG_DATA_HOME"};
    ScopedEnvVar dataDirs{"XDG_DATA_DIRS"};
    ScopedEnvVar stateHome{"XDG_STATE_HOME"};
    ScopedEnvVar runtimeDir{"XDG_RUNTIME_DIR"};
    ScopedEnvVar desktop{"XDG_CURRENT_DESKTOP"};
    ScopedEnvVar socketEnv{"PHOSPHOR_PLACEMENT_SOCKET"};

    IsolatedSessionEnv()
    {
        if (!root.isValid()) {
            return;
        }
        const QString cfg = root.filePath(QStringLiteral("config"));
        const QString data = root.filePath(QStringLiteral("data"));
        const QString sysData = root.filePath(QStringLiteral("sysdata"));
        const QString state = root.filePath(QStringLiteral("state"));
        const QString runtime = root.filePath(QStringLiteral("runtime"));
        QDir().mkpath(cfg);
        QDir().mkpath(data);
        QDir().mkpath(sysData);
        QDir().mkpath(state);
        QDir().mkpath(runtime);
        QFile::setPermissions(runtime, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        configHome.set(cfg.toUtf8());
        dataHome.set(data.toUtf8());
        dataDirs.set(sysData.toUtf8());
        stateHome.set(state.toUtf8());
        runtimeDir.set(runtime.toUtf8());
        desktop.unset();
        socketEnv.set(root.filePath(QStringLiteral("placement-test.sock")).toUtf8());
    }

    QString configPathFor(const QString& hostId) const
    {
        return root.filePath(QStringLiteral("config/phosphor-works/%1/config.json").arg(hostId));
    }

    QString socketPath() const
    {
        return root.filePath(QStringLiteral("placement-test.sock"));
    }

    bool writeDescriptor(const QString& id, const QString& name, const QStringList& desktops,
                         const QString& socketRole = QStringLiteral("phosphor-placement"),
                         std::optional<int> configVersion = std::nullopt, const QStringList& capabilities = {},
                         const QJsonObject& programNames = {}) const
    {
        const QString dirPath = root.filePath(QStringLiteral("sysdata/phosphor-works/placement-hosts"));
        if (!QDir().mkpath(dirPath)) {
            return false;
        }
        QJsonObject obj;
        obj.insert(QStringLiteral("Id"), id);
        obj.insert(QStringLiteral("Name"), name);
        obj.insert(QStringLiteral("SocketRole"), socketRole);
        obj.insert(QStringLiteral("Backend"), QStringLiteral("json"));
        obj.insert(QStringLiteral("ConfigPath"),
                   QStringLiteral("$XDG_CONFIG_HOME/phosphor-works/%1/config.json").arg(id));
        if (configVersion.has_value()) {
            obj.insert(QStringLiteral("ConfigVersion"), *configVersion);
        }
        QJsonArray desktopArr;
        for (const QString& entry : desktops) {
            desktopArr.append(entry);
        }
        obj.insert(QStringLiteral("Desktops"), desktopArr);
        if (!capabilities.isEmpty()) {
            QJsonArray capArr;
            for (const QString& cap : capabilities) {
                capArr.append(cap);
            }
            obj.insert(QStringLiteral("Capabilities"), capArr);
        }
        if (!programNames.isEmpty()) {
            obj.insert(QStringLiteral("ProgramNames"), programNames);
        }

        QFile file(dirPath + QLatin1Char('/') + id + QStringLiteral(".json"));
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return false;
        }
        const QByteArray bytes = QJsonDocument(obj).toJson(QJsonDocument::Indented);
        return file.write(bytes) == bytes.size();
    }
};

struct NeutralHostLoad
{
    QTemporaryDir sentinelDir;
    PhosphorControl::ApplicationController app;
    std::unique_ptr<PhosphorControl::ModuleHost> host;
    bool loaded = false;
    QString error;

    NeutralHostLoad()
        : sentinelDir(stagingTemplate(QStringLiteral("neutral-host")))
    {
        if (!sentinelDir.isValid()) {
            error = sentinelDir.errorString();
            return;
        }
        const QString modules = stagedModules(&error);
        if (modules.isEmpty()) {
            return;
        }
        host = std::make_unique<PhosphorControl::ModuleHost>(&app);
        host->setSearchPaths({{modules, PhosphorRegistry::PluginOrigin::Development}});
        host->setSentinelPath(sentinelDir.filePath(QStringLiteral("control-loading")));
        host->setLiveReload(false);
        host->setLocale(QLocale::c());
        host->setPrimaryModule(QStringLiteral("placement"));
        host->start();
        loaded = host->loadModule(QStringLiteral("placement"), &error);
    }

    PhosphorControl::PageController* controller(const QString& localId) const
    {
        return app.registry()->controller(QStringLiteral("placement:") + localId);
    }

    QVariantMap parts(const QString& localId) const
    {
        const PhosphorControl::PageController* page = controller(localId);
        return page != nullptr ? page->property("parts").toMap() : QVariantMap();
    }
};

QString configFilePathOf(const NeutralHostLoad& load)
{
    const QVariantMap generalParts = load.parts(QStringLiteral("general"));
    QObject* edits = generalParts.value(QStringLiteral("edits")).value<QObject*>();
    if (edits == nullptr || edits->parent() == nullptr) {
        return {};
    }
    for (QObject* child : edits->parent()->children()) {
        if (child != nullptr && child->metaObject()->indexOfSignal("unreadableChanged()") >= 0
            && child->metaObject()->indexOfProperty("path") >= 0) {
            return child->property("path").toString();
        }
    }
    return {};
}

/// Flip the first boolean setting on @p localId and apply all changes.
bool flipBoolSettingAndSave(NeutralHostLoad& load, const QString& localId)
{
    auto* page = qobject_cast<PhosphorControl::ConfigPageController*>(load.controller(localId));
    if (page == nullptr || page->values() == nullptr) {
        return false;
    }
    for (const QString& anchor : page->anchors()) {
        const QVariant value = page->values()->value(anchor);
        if (value.typeId() == QMetaType::Bool) {
            page->values()->setProperty(anchor.toUtf8().constData(), !value.toBool());
            load.app.applyAll();
            return true;
        }
    }
    return false;
}

} // namespace

class TestPlacementModuleHostDiscovery : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        // Before setAppDirectoryName() runs, Settings with an injected
        // JsonBackend and no RuleStore derives rules.json beside that backend
        // without reading PhosphorPaths::appDirectoryName().
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            const QString customConfig = dir.filePath(QStringLiteral("pre-init-host/config.json"));
            QVERIFY(QDir().mkpath(QFileInfo(customConfig).absolutePath()));
            std::unique_ptr<PhosphorConfig::IBackend> backend =
                PhosphorEngineRuntime::createConfigBackend(customConfig);
            QVERIFY(backend != nullptr);
            PhosphorEngineRuntime::Settings settings(backend.get(), nullptr, nullptr, nullptr);
            QCOMPARE(settings.configFilePath(), customConfig);
            QCOMPARE(settings.rulesFilePath(),
                     PhosphorEngineRuntime::ConfigDefaults::rulesFilePathBeside(customConfig));
        }

        // A neutral settings host: its own app directory does NOT match any
        // placement host, and it does NOT call setPlacementSettingsHost().
        PhosphorPaths::setAppDirectoryName(QStringLiteral("neutral-settings-host"));
        QVERIFY(!PhosphorEngineRuntime::hasPlacementSettingsHost());
    }

    /// Without a host descriptor or an explicit PlacementSettingsHost, placement
    /// loads cleanly with zero bound pages and omits every declared page. It
    /// creates no config file and emits zero warnings.
    void noHostDescriptor_omitsAllPagesCleanlyWithZeroWarnings()
    {
        IsolatedSessionEnv env;
        QVERIFY(env.root.isValid());
        env.desktop.set("DesktopAlpha");

        QTest::failOnWarning();
        NeutralHostLoad load;
        QVERIFY2(load.loaded, qPrintable(load.error));
        QCOMPARE(
            load.host->state(QStringLiteral("placement")),
            std::optional<PhosphorControl::ModuleHost::ModuleState>(PhosphorControl::ModuleHost::ModuleState::Loaded));
        QVERIFY(load.host->boundPages(QStringLiteral("placement")).isEmpty());
        QVERIFY(load.host->moduleDomains(QStringLiteral("placement")).isEmpty());

        const auto meta = load.host->metadata(QStringLiteral("placement"));
        QVERIFY(meta.has_value());
        QCOMPARE(load.host->omittedPages(QStringLiteral("placement")).size(), meta->pages.size());
        QVERIFY(!QFile::exists(env.configPathFor(QStringLiteral("neutral-settings-host"))));
    }

    /// A neutral host process discovers the installed host descriptor through
    /// HostDirectory and reads/writes that host's config.json (not the neutral
    /// process's own config directory).
    void neutralHost_discoversDescriptorAndWritesHostConfig()
    {
        IsolatedSessionEnv env;
        QVERIFY(env.root.isValid());
        QVERIFY(env.writeDescriptor(QStringLiteral("alpha"), QStringLiteral("Alpha Host"),
                                    {QStringLiteral("DesktopAlpha")}));
        env.desktop.set("DesktopAlpha");

        QTest::failOnWarning();
        NeutralHostLoad load;
        QVERIFY2(load.loaded, qPrintable(load.error));
        QVERIFY(!load.host->boundPages(QStringLiteral("placement")).isEmpty());

        const QString expectedConfig = env.configPathFor(QStringLiteral("alpha"));
        QCOMPARE(configFilePathOf(load), expectedConfig);

        // Default PlacementSettingsHost capabilities when none is installed:
        // workspaces omitted, window appearance shown.
        QVERIFY(load.host->omittedPages(QStringLiteral("placement")).contains(QStringLiteral("placement:workspaces")));
        QCOMPARE(
            load.parts(QStringLiteral("window-appearance")).value(QStringLiteral("appliesWindowAppearance")).toBool(),
            true);

        // Saving a setting writes to alpha's config.json, never to neutral-settings-host's.
        QVERIFY(flipBoolSettingAndSave(load, QStringLiteral("general")));
        QTRY_VERIFY(!load.app.isDirty());
        QVERIFY2(QFile::exists(expectedConfig), qPrintable(expectedConfig));
        QVERIFY(!QFile::exists(env.configPathFor(QStringLiteral("neutral-settings-host"))));
    }

    /// The page Motion gets the name that the host gives its layout editor. It
    /// is empty for a descriptor without the name, such as one of an older version.
    void motionPage_getsTheNameOfTheLayoutEditor_data()
    {
        QTest::addColumn<QJsonObject>("programNames");
        QTest::addColumn<QString>("expected");
        QTest::newRow("no names") << QJsonObject() << QString();
        QTest::newRow("another program") << QJsonObject{{QStringLiteral("other-program"), QStringLiteral("Other")}}
                                         << QString();
        QTest::newRow("named") << QJsonObject{{QStringLiteral("layout-editor"), QStringLiteral("Zone Painter")}}
                               << QStringLiteral("Zone Painter");
    }

    void motionPage_getsTheNameOfTheLayoutEditor()
    {
        QFETCH(QJsonObject, programNames);
        QFETCH(QString, expected);
        IsolatedSessionEnv env;
        QVERIFY(env.root.isValid());
        QVERIFY(env.writeDescriptor(QStringLiteral("alpha"), QStringLiteral("Alpha Host"),
                                    {QStringLiteral("DesktopAlpha")}, QStringLiteral("phosphor-placement"),
                                    std::nullopt, {}, programNames));
        env.desktop.set("DesktopAlpha");

        NeutralHostLoad load;
        QVERIFY2(load.loaded, qPrintable(load.error));
        QCOMPARE(configFilePathOf(load), env.configPathFor(QStringLiteral("alpha")));
        const QVariantMap parts = load.parts(QStringLiteral("animations-motion"));
        QVERIFY(parts.contains(QStringLiteral("layoutEditorName")));
        QCOMPARE(parts.value(QStringLiteral("layoutEditorName")).toString(), expected);
    }

    /// A neutral host registers nothing of the engine. The module then finds the
    /// shared packs, keeps the decorations of the host at each path of the
    /// engine, and knows the rule actions and fields of placement.
    void neutralHost_getsTheRegistrationsOfTheEngine()
    {
        IsolatedSessionEnv env;
        QVERIFY(env.root.isValid());
        QVERIFY(env.writeDescriptor(QStringLiteral("alpha"), QStringLiteral("Alpha Host"),
                                    {QStringLiteral("DesktopAlpha")}));
        env.desktop.set("DesktopAlpha");

        const auto write = [](const QString& path, const QByteArray& bytes) {
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile file(path);
            return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(bytes) == bytes.size();
        };
        const QString pack = env.root.filePath(QStringLiteral("sysdata/phosphor-works/shaders/surface/ember/"));
        QVERIFY(write(pack + QStringLiteral("effect.frag"), "void main() {}\n"));
        QVERIFY(write(pack + QStringLiteral("metadata.json"),
                      R"({"id": "ember", "name": "Ember", "fragmentShader": "effect.frag"})"));
        QVERIFY(write(env.configPathFor(QStringLiteral("alpha")), R"({"_version": 1, "Decorations":
            {"DecorationProfileTree": {"overrides": [
                {"path": "popup.cheatsheet", "profile": {"chain": ["ember"]}}]}}})"));

        NeutralHostLoad load;
        QVERIFY2(load.loaded, qPrintable(load.error));
        QCOMPARE(PhosphorSurfaceShaders::surfacePackDataSubdir(),
                 PhosphorPaths::commonDataSubdir(QStringLiteral("shaders/surface")));
        QCOMPARE(PhosphorZoneRendering::overlayPackDataSubdir(),
                 PhosphorPaths::commonDataSubdir(QStringLiteral("shaders/overlays")));

        QObject* const decorations =
            load.parts(QStringLiteral("library")).value(QStringLiteral("decorations")).value<QObject*>();
        QVERIFY(decorations != nullptr);
        QVariantList packs;
        QVERIFY(QMetaObject::invokeMethod(decorations, "availableShaderEffects", Q_RETURN_ARG(QVariantList, packs)));
        QVERIFY(std::ranges::any_of(packs, [](const QVariant& row) {
            return row.toMap().value(QStringLiteral("name")).toString() == QLatin1String("Ember");
        }));
        bool kept = false;
        QVERIFY(QMetaObject::invokeMethod(decorations, "hasOverride", Q_RETURN_ARG(bool, kept),
                                          Q_ARG(QString, QStringLiteral("popup.cheatsheet"))));
        QVERIFY(kept);

        QVERIFY(!PhosphorRules::ActionRegistry::instance().registeredTypes().isEmpty());
        for (const PhosphorRules::FieldDefinition& field : PhosphorEngineRules::placementFieldDefinitions()) {
            QVERIFY2(PhosphorRules::FieldRegistry::instance().isRegistered(field.field), qPrintable(field.wire));
        }
    }

    /// With two host descriptors installed, the running host whose PID matches
    /// the HostDirectory record wins regardless of XDG_CURRENT_DESKTOP.
    void twoHostDescriptors_runningHostWinsOverDesktop()
    {
        IsolatedSessionEnv env;
        QVERIFY(env.root.isValid());
        QVERIFY(env.writeDescriptor(QStringLiteral("alpha"), QStringLiteral("Alpha Host"),
                                    {QStringLiteral("DesktopAlpha")}));
        QVERIFY(
            env.writeDescriptor(QStringLiteral("beta"), QStringLiteral("Beta Host"), {QStringLiteral("DesktopBeta")}));

        PhosphorIpc::IpcRouter router;
        QVERIFY(router.start(env.socketPath()));
        const auto stopRouter = qScopeGuard([&router] {
            router.stop();
        });

        const QString betaConfig = env.configPathFor(QStringLiteral("beta"));
        PhosphorConfig::HostDirectory hosts{QString{PhosphorProtocol::Service::HostApi}};
        QVERIFY(hosts.writeRecord(QStringLiteral("beta"), betaConfig, QCoreApplication::applicationPid()));

        // XDG_CURRENT_DESKTOP names alpha's desktop, yet running beta must win.
        env.desktop.set("DesktopAlpha");

        QTest::failOnWarning();
        NeutralHostLoad load;
        QVERIFY2(load.loaded, qPrintable(load.error));
        QCOMPARE(configFilePathOf(load), betaConfig);

        QVERIFY(flipBoolSettingAndSave(load, QStringLiteral("general")));
        QTRY_VERIFY(!load.app.isDirty());
        QVERIFY(QFile::exists(betaConfig));
        QVERIFY(!QFile::exists(env.configPathFor(QStringLiteral("alpha"))));
        QVERIFY(!QFile::exists(env.configPathFor(QStringLiteral("neutral-settings-host"))));
    }

    /// With two host descriptors installed and no host running, XDG_CURRENT_DESKTOP
    /// selects the matching host, and an unrelated desktop omits all pages cleanly.
    void twoHostDescriptors_currentDesktopFallbackWhenNoneRuns()
    {
        IsolatedSessionEnv env;
        QVERIFY(env.root.isValid());
        QVERIFY(env.writeDescriptor(QStringLiteral("alpha"), QStringLiteral("Alpha Host"),
                                    {QStringLiteral("DesktopAlpha")}));
        QVERIFY(
            env.writeDescriptor(QStringLiteral("beta"), QStringLiteral("Beta Host"), {QStringLiteral("DesktopBeta")}));

        QTest::failOnWarning();

        env.desktop.set("DesktopAlpha");
        {
            NeutralHostLoad load;
            QVERIFY2(load.loaded, qPrintable(load.error));
            QCOMPARE(configFilePathOf(load), env.configPathFor(QStringLiteral("alpha")));
        }

        env.desktop.set("DesktopBeta");
        {
            NeutralHostLoad load;
            QVERIFY2(load.loaded, qPrintable(load.error));
            QCOMPARE(configFilePathOf(load), env.configPathFor(QStringLiteral("beta")));
        }

        env.desktop.set("UnrelatedDesktop");
        {
            NeutralHostLoad load;
            QVERIFY2(load.loaded, qPrintable(load.error));
            QVERIFY(load.host->boundPages(QStringLiteral("placement")).isEmpty());
            const auto meta = load.host->metadata(QStringLiteral("placement"));
            QVERIFY(meta.has_value());
            QCOMPARE(load.host->omittedPages(QStringLiteral("placement")).size(), meta->pages.size());
        }
    }

    /// With two distinct host descriptors carrying different Capabilities arrays
    /// and config.json paths, placement.so exposes each host's capabilities,
    /// gates workspaces and window-appearance UI on those capabilities, and
    /// writes edits strictly to the active host's config.json.
    void twoHostDescriptors_capabilitiesGateUiAndIsolateConfigWrites()
    {
        IsolatedSessionEnv env;
        QVERIFY(env.root.isValid());
        QVERIFY(env.writeDescriptor(QStringLiteral("host-alpha"), QStringLiteral("Host Alpha"),
                                    {QStringLiteral("DesktopAlpha")}, QStringLiteral("phosphor-placement"),
                                    std::nullopt,
                                    {QStringLiteral("dynamic-workspaces"), QStringLiteral("kwin-effects")}));
        QVERIFY(
            env.writeDescriptor(QStringLiteral("host-beta"), QStringLiteral("Host Beta"),
                                {QStringLiteral("DesktopBeta")}, QStringLiteral("phosphor-placement"), std::nullopt,
                                {QStringLiteral("compositor-outputs"), QStringLiteral("external-window-decorations")}));

        const QString alphaConfig = env.configPathFor(QStringLiteral("host-alpha"));
        const QString betaConfig = env.configPathFor(QStringLiteral("host-beta"));

        QTest::failOnWarning();

        // 1. Active host is host-alpha: dynamic-workspaces + kwin-effects enabled.
        env.desktop.set("DesktopAlpha");
        {
            NeutralHostLoad load;
            QVERIFY2(load.loaded, qPrintable(load.error));
            QCOMPARE(configFilePathOf(load), alphaConfig);

            QObject* hostPart = load.parts(QStringLiteral("general")).value(QStringLiteral("host")).value<QObject*>();
            QVERIFY(hostPart != nullptr);
            QCOMPARE(hostPart->property("hostId").toString(), QStringLiteral("host-alpha"));
            QCOMPARE(hostPart->property("hostName").toString(), QStringLiteral("Host Alpha"));
            bool hasKWinEffects = false;
            bool hasCompositorOutputs = true;
            QVERIFY(QMetaObject::invokeMethod(hostPart, "hasCapability", Q_RETURN_ARG(bool, hasKWinEffects),
                                              Q_ARG(QString, QStringLiteral("kwin-effects"))));
            QVERIFY(QMetaObject::invokeMethod(hostPart, "hasCapability", Q_RETURN_ARG(bool, hasCompositorOutputs),
                                              Q_ARG(QString, QStringLiteral("compositor-outputs"))));
            QVERIFY(hasKWinEffects);
            QVERIFY(!hasCompositorOutputs);

            // dynamic-workspaces capability keeps workspaces pages bound; window appearance shown.
            QVERIFY(
                !load.host->omittedPages(QStringLiteral("placement")).contains(QStringLiteral("placement:workspaces")));
            QCOMPARE(load.parts(QStringLiteral("window-appearance"))
                         .value(QStringLiteral("appliesWindowAppearance"))
                         .toBool(),
                     true);

            QVERIFY(flipBoolSettingAndSave(load, QStringLiteral("general")));
            QTRY_VERIFY(!load.app.isDirty());
            QVERIFY(QFile::exists(alphaConfig));
            QVERIFY(!QFile::exists(betaConfig));
        }

        const QByteArray alphaSnapshot = [&alphaConfig] {
            QFile f(alphaConfig);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        }();
        QVERIFY(!alphaSnapshot.isEmpty());

        // 2. Switch to host-beta: compositor-outputs + external-window-decorations, no dynamic-workspaces.
        env.desktop.set("DesktopBeta");
        {
            NeutralHostLoad load;
            QVERIFY2(load.loaded, qPrintable(load.error));
            QCOMPARE(configFilePathOf(load), betaConfig);

            QObject* hostPart = load.parts(QStringLiteral("general")).value(QStringLiteral("host")).value<QObject*>();
            QVERIFY(hostPart != nullptr);
            QCOMPARE(hostPart->property("hostId").toString(), QStringLiteral("host-beta"));
            bool hasKWinEffects = true;
            bool hasCompositorOutputs = false;
            QVERIFY(QMetaObject::invokeMethod(hostPart, "hasCapability", Q_RETURN_ARG(bool, hasKWinEffects),
                                              Q_ARG(QString, QStringLiteral("kwin-effects"))));
            QVERIFY(QMetaObject::invokeMethod(hostPart, "hasCapability", Q_RETURN_ARG(bool, hasCompositorOutputs),
                                              Q_ARG(QString, QStringLiteral("compositor-outputs"))));
            QVERIFY(!hasKWinEffects);
            QVERIFY(hasCompositorOutputs);

            // Workspaces omitted; external-window-decorations disables window appearance.
            QVERIFY(
                load.host->omittedPages(QStringLiteral("placement")).contains(QStringLiteral("placement:workspaces")));
            QCOMPARE(load.parts(QStringLiteral("window-appearance"))
                         .value(QStringLiteral("appliesWindowAppearance"))
                         .toBool(),
                     false);

            QVERIFY(flipBoolSettingAndSave(load, QStringLiteral("general")));
            QTRY_VERIFY(!load.app.isDirty());
            QVERIFY(QFile::exists(betaConfig));
        }

        // host-alpha's config.json stayed byte-for-byte untouched while editing host-beta.
        QFile alphaAfter(alphaConfig);
        QVERIFY(alphaAfter.open(QIODevice::ReadOnly));
        QCOMPARE(alphaAfter.readAll(), alphaSnapshot);
    }

    /// placement.so embeds the public-header ABI digest for both PhosphorLibs
    /// and PhosphorEngineLibs and fits the libraries loaded in this process.
    void abiStamp_carriesPublicHeaderDigestsAndMatchesLoadedLibraries()
    {
        const QJsonObject metaData = QPluginLoader(modulePluginPath()).metaData();
        QString parseError;
        const auto stamp = PhosphorRegistry::parseAbiStamp(metaData, &parseError);
        QVERIFY2(stamp.has_value(), qPrintable(parseError));

        bool hasLibs = false;
        bool hasEngineLibs = false;
        for (const PhosphorRegistry::RepositoryVersion& entry : *stamp) {
            QCOMPARE(entry.digest.size(), PhosphorRegistry::AbiDigestLength);
            if (entry.repository == QLatin1String("PhosphorLibs")) {
                hasLibs = true;
            } else if (entry.repository == QLatin1String("PhosphorEngineLibs")) {
                hasEngineLibs = true;
            }
        }
        QVERIFY2(hasLibs, "placement.so ABI stamp is missing PhosphorLibs");
        QVERIFY2(hasEngineLibs, "placement.so ABI stamp is missing PhosphorEngineLibs");

        const QList<PhosphorRegistry::RepositoryVersion> loaded = PhosphorRegistry::loadedRepositories();
        QVERIFY(!loaded.isEmpty());
        const QString mismatch = PhosphorRegistry::abiMismatch(*stamp, loaded);
        QVERIFY2(mismatch.isEmpty(), qPrintable(mismatch));
    }

    /// A version-1 foreign host loads and saves cleanly in both write orders.
    /// A version-12 migration host stays installed in the same neutral process.
    void hostScopedConfigVersion_foreignVersionOneHostWorksInBothWriteOrders()
    {
        QVERIFY(!PhosphorEngineRuntime::hasPlacementSettingsHost());
        static QString s_alphaPath;
        const auto savedHost = PhosphorEngineRuntime::configMigrationHost();
        const auto restoreHost = qScopeGuard([savedHost] {
            if (PhosphorEngineRuntime::configMigrationHost().schemaVersion != savedHost.schemaVersion) {
                QTest::ignoreMessage(QtWarningMsg,
                                     QRegularExpression(QStringLiteral("installed after the schema version")));
            }
            PhosphorEngineRuntime::setConfigMigrationHost(savedHost);
        });

        const auto readJsonFile = [](const QString& path) -> QJsonObject {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly)) {
                return {};
            }
            return QJsonDocument::fromJson(file.readAll()).object();
        };

        const auto hasConversionNotice = [](const NeutralHostLoad& load) -> bool {
            const QList<PhosphorControl::Notice*> notices = load.host->notices(QStringLiteral("placement"));
            for (const PhosphorControl::Notice* notice : notices) {
                if (notice != nullptr && notice->text().contains(QLatin1String("could not be converted"))) {
                    return true;
                }
            }
            return false;
        };

        const auto installMigrationHost = [](const QString& alphaConfigPath) {
            s_alphaPath = alphaConfigPath;
            PhosphorEngineRuntime::ConfigMigrationHost host;
            host.schemaVersion = 12;
            host.configFilePath = []() {
                return s_alphaPath;
            };
            host.conversionIsDue = [](const QJsonObject&) {
                return true;
            };
            PhosphorEngineRuntime::setConfigMigrationHost(host);
        };

        // Order A: host ("beta", ConfigVersion 1) writes config.json first with a
        // non-default setting while a version-12 migration host is installed.
        {
            IsolatedSessionEnv env;
            QVERIFY(env.root.isValid());
            QVERIFY(env.writeDescriptor(QStringLiteral("alpha"), QStringLiteral("Alpha Host"),
                                        {QStringLiteral("DesktopAlpha")}, QStringLiteral("phosphor-placement"), 12));
            QVERIFY(env.writeDescriptor(QStringLiteral("beta"), QStringLiteral("Beta Host"),
                                        {QStringLiteral("DesktopBeta")}, QStringLiteral("phosphor-placement"), 1));
            env.desktop.set("DesktopBeta");

            (void)PhosphorEngineRuntime::configSchemaVersion();
            QTest::ignoreMessage(QtWarningMsg,
                                 QRegularExpression(QStringLiteral("installed after the schema version")));
            installMigrationHost(env.configPathFor(QStringLiteral("alpha")));

            const QString betaConfig = env.configPathFor(QStringLiteral("beta"));
            QVERIFY(QDir().mkpath(QFileInfo(betaConfig).absolutePath()));
            const QJsonObject initialDoc{
                {PhosphorEngineRuntime::ConfigDefaults::versionKey(), 1},
                {QStringLiteral("Snapping"),
                 QJsonObject{{QStringLiteral("Effects"), QJsonObject{{QStringLiteral("ShowOsd"), false}}}}},
            };
            QFile file(betaConfig);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(file.write(QJsonDocument(initialDoc).toJson()) > 0);
            file.close();

            QTest::failOnWarning();
            NeutralHostLoad load;
            QVERIFY2(load.loaded, qPrintable(load.error));
            QCOMPARE(configFilePathOf(load), betaConfig);
            QVERIFY(!hasConversionNotice(load));

            auto* general =
                qobject_cast<PhosphorControl::ConfigPageController*>(load.controller(QStringLiteral("general")));
            QVERIFY(general != nullptr);
            QVERIFY(general->values() != nullptr);
            QCOMPARE(general->values()->value(QStringLiteral("showOsd")).toBool(), false);

            // Edit another setting and save: _version stays 1 and ShowOsd stays false.
            general->values()->setProperty("osdOnLayoutSwitch", false);
            load.app.applyAll();
            QTRY_VERIFY(!load.app.isDirty());

            const QJsonObject saved = readJsonFile(betaConfig);
            QCOMPARE(saved.value(PhosphorEngineRuntime::ConfigDefaults::versionKey()).toInt(), 1);
            QCOMPARE(saved.value(QStringLiteral("Snapping"))
                         .toObject()
                         .value(QStringLiteral("Effects"))
                         .toObject()
                         .value(QStringLiteral("ShowOsd"))
                         .toBool(true),
                     false);
            QCOMPARE(saved.value(QStringLiteral("Snapping"))
                         .toObject()
                         .value(QStringLiteral("Effects"))
                         .toObject()
                         .value(QStringLiteral("OsdOnLayoutSwitch"))
                         .toBool(true),
                     false);
        }

        // Order B: placement.so writes beta/config.json first (no file on disk yet),
        // then a second load reads back the persisted non-default value cleanly.
        {
            IsolatedSessionEnv env;
            QVERIFY(env.root.isValid());
            QVERIFY(env.writeDescriptor(QStringLiteral("alpha"), QStringLiteral("Alpha Host"),
                                        {QStringLiteral("DesktopAlpha")}, QStringLiteral("phosphor-placement"), 12));
            QVERIFY(env.writeDescriptor(QStringLiteral("beta"), QStringLiteral("Beta Host"),
                                        {QStringLiteral("DesktopBeta")}, QStringLiteral("phosphor-placement"), 1));
            env.desktop.set("DesktopBeta");

            installMigrationHost(env.configPathFor(QStringLiteral("alpha")));

            const QString betaConfig = env.configPathFor(QStringLiteral("beta"));
            QVERIFY(!QFile::exists(betaConfig));

            {
                NeutralHostLoad load;
                QVERIFY2(load.loaded, qPrintable(load.error));
                QCOMPARE(configFilePathOf(load), betaConfig);
                QVERIFY(!hasConversionNotice(load));

                auto* general =
                    qobject_cast<PhosphorControl::ConfigPageController*>(load.controller(QStringLiteral("general")));
                QVERIFY(general != nullptr);
                QVERIFY(general->values() != nullptr);
                QCOMPARE(general->values()->value(QStringLiteral("showOsd")).toBool(), true);
                general->values()->setProperty("showOsd", false);
                load.app.applyAll();
                QTRY_VERIFY(!load.app.isDirty());
            }

            QVERIFY(QFile::exists(betaConfig));
            const QJsonObject saved = readJsonFile(betaConfig);
            QCOMPARE(saved.value(PhosphorEngineRuntime::ConfigDefaults::versionKey()).toInt(), 1);
            QCOMPARE(saved.value(QStringLiteral("Snapping"))
                         .toObject()
                         .value(QStringLiteral("Effects"))
                         .toObject()
                         .value(QStringLiteral("ShowOsd"))
                         .toBool(true),
                     false);

            NeutralHostLoad reload;
            QVERIFY2(reload.loaded, qPrintable(reload.error));
            QCOMPARE(configFilePathOf(reload), betaConfig);
            QVERIFY(!hasConversionNotice(reload));
            auto* general =
                qobject_cast<PhosphorControl::ConfigPageController*>(reload.controller(QStringLiteral("general")));
            QVERIFY(general != nullptr);
            QVERIFY(general->values() != nullptr);
            QCOMPARE(general->values()->value(QStringLiteral("showOsd")).toBool(), false);
        }
    }

    /// A version-12 migration host enforces old-version protection on its own
    /// config file. Its conversionIsDue callback also fires in a neutral host
    /// through ConfigMigrationHost::configFilePath.
    void hostScopedConfigVersion_migrationHostEnforcesOldVersionAndConversionIsDue()
    {
        QVERIFY(!PhosphorEngineRuntime::hasPlacementSettingsHost());
        static QString s_alphaPath;
        static bool s_conversionDue = false;
        const auto savedHost = PhosphorEngineRuntime::configMigrationHost();
        const auto restoreHost = qScopeGuard([savedHost] {
            if (PhosphorEngineRuntime::configMigrationHost().schemaVersion != savedHost.schemaVersion) {
                QTest::ignoreMessage(QtWarningMsg,
                                     QRegularExpression(QStringLiteral("installed after the schema version")));
            }
            PhosphorEngineRuntime::setConfigMigrationHost(savedHost);
        });

        const auto hasConversionNotice = [](const NeutralHostLoad& load) -> bool {
            const QList<PhosphorControl::Notice*> notices = load.host->notices(QStringLiteral("placement"));
            for (const PhosphorControl::Notice* notice : notices) {
                if (notice != nullptr && notice->text().contains(QLatin1String("could not be converted"))) {
                    return true;
                }
            }
            return false;
        };

        const auto installMigrationHost = [](const QString& alphaConfigPath, bool conversionDue) {
            s_alphaPath = alphaConfigPath;
            s_conversionDue = conversionDue;
            PhosphorEngineRuntime::ConfigMigrationHost host;
            host.schemaVersion = 12;
            host.configFilePath = []() {
                return s_alphaPath;
            };
            host.conversionIsDue = [](const QJsonObject&) {
                return s_conversionDue;
            };
            PhosphorEngineRuntime::setConfigMigrationHost(host);
        };

        // Case 1: Old version (11) on a version-12 host ("alpha") reports conversion
        // waiting and refuses to overwrite the file on disk.
        {
            IsolatedSessionEnv env;
            QVERIFY(env.root.isValid());
            QVERIFY(env.writeDescriptor(QStringLiteral("alpha"), QStringLiteral("Alpha Host"),
                                        {QStringLiteral("DesktopAlpha")}, QStringLiteral("phosphor-placement"), 12));
            env.desktop.set("DesktopAlpha");

            const QString alphaConfig = env.configPathFor(QStringLiteral("alpha"));
            (void)PhosphorEngineRuntime::configSchemaVersion();
            QTest::ignoreMessage(QtWarningMsg,
                                 QRegularExpression(QStringLiteral("installed after the schema version")));
            installMigrationHost(alphaConfig, false);

            QVERIFY(QDir().mkpath(QFileInfo(alphaConfig).absolutePath()));
            const QByteArray oldBytes = R"({"_version": 11, "Old": {"Key": 1}})";
            QFile file(alphaConfig);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(file.write(oldBytes) == oldBytes.size());
            file.close();

            NeutralHostLoad load;
            QVERIFY2(load.loaded, qPrintable(load.error));
            QCOMPARE(configFilePathOf(load), alphaConfig);
            QVERIFY(hasConversionNotice(load));

            QVERIFY(flipBoolSettingAndSave(load, QStringLiteral("general")));
            QFile after(alphaConfig);
            QVERIFY(after.open(QIODevice::ReadOnly));
            QCOMPARE(after.readAll(), oldBytes);
        }

        // Case 2: Neutral host conversionIsDue fires for alpha's configFilePath even
        // when PhosphorPaths::appDirectoryName() is "neutral-settings-host".
        {
            IsolatedSessionEnv env;
            QVERIFY(env.root.isValid());
            QVERIFY(env.writeDescriptor(QStringLiteral("alpha"), QStringLiteral("Alpha Host"),
                                        {QStringLiteral("DesktopAlpha")}, QStringLiteral("phosphor-placement"), 12));
            env.desktop.set("DesktopAlpha");

            const QString alphaConfig = env.configPathFor(QStringLiteral("alpha"));
            installMigrationHost(alphaConfig, true);

            NeutralHostLoad load;
            QVERIFY2(load.loaded, qPrintable(load.error));
            QCOMPARE(configFilePathOf(load), alphaConfig);
            QVERIFY(hasConversionNotice(load));
        }
    }

    /// An explicit PlacementSettingsHost keeps the legacy ConfigDefaults
    /// fallback when no host descriptor is installed. HostDirectory still wins
    /// when a descriptor matches, and host capabilities apply in both cases.
    ///
    /// Runs last because setPlacementSettingsHost() is process-wide.
    void explicitHostFallback_preservesLegacyAndCapabilities()
    {
        // Ensure placementSettingsHost() has been read even when this slot runs
        // standalone, so the late-install warning is deterministic.
        (void)PhosphorEngineRuntime::placementSettingsHost();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("installed after the module read it")));
        PhosphorEngineRuntime::PlacementSettingsHost host;
        host.supportsDynamicWorkspaces = true;
        host.appliesWindowAppearance = false;
        PhosphorEngineRuntime::setPlacementSettingsHost(host);
        QVERIFY(PhosphorEngineRuntime::hasPlacementSettingsHost());

        // 1. No host descriptor installed -> falls back to ConfigDefaults::configFilePath().
        {
            IsolatedSessionEnv env;
            QVERIFY(env.root.isValid());
            env.desktop.set("DesktopAlpha");

            NeutralHostLoad load;
            QVERIFY2(load.loaded, qPrintable(load.error));
            QCOMPARE(configFilePathOf(load), PhosphorEngineRuntime::ConfigDefaults::configFilePath());
            QVERIFY(load.host->omittedPages(QStringLiteral("placement")).isEmpty());
            QCOMPARE(load.parts(QStringLiteral("window-appearance"))
                         .value(QStringLiteral("appliesWindowAppearance"))
                         .toBool(),
                     false);
        }

        // 2. Host descriptor installed -> HostDirectory wins for configPath
        //    while PlacementSettingsHost capabilities still apply.
        {
            IsolatedSessionEnv env;
            QVERIFY(env.root.isValid());
            QVERIFY(env.writeDescriptor(QStringLiteral("alpha"), QStringLiteral("Alpha Host"),
                                        {QStringLiteral("DesktopAlpha")}));
            env.desktop.set("DesktopAlpha");

            NeutralHostLoad load;
            QVERIFY2(load.loaded, qPrintable(load.error));
            QCOMPARE(configFilePathOf(load), env.configPathFor(QStringLiteral("alpha")));
            QVERIFY(load.host->omittedPages(QStringLiteral("placement")).isEmpty());
            QCOMPARE(load.parts(QStringLiteral("window-appearance"))
                         .value(QStringLiteral("appliesWindowAppearance"))
                         .toBool(),
                     false);
        }
    }
};

QTEST_MAIN(TestPlacementModuleHostDiscovery)
#include "test_placement_module_host_discovery.moc"
