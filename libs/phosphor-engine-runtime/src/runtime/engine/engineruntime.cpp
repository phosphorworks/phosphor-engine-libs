// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/EngineRuntime.h>

#include "config/configmistakes_p.h"
#include "config/settingsfilenotice.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QStandardPaths>

#include <PhosphorAnimation/CurveLoader.h>
#include <PhosphorAnimation/CurveRegistry.h>
#include <PhosphorAnimation/PhosphorProfileRegistry.h>
#include <PhosphorAnimation/Profile.h>
#include <PhosphorAnimation/ProfilePaths.h>

// The header holds m_presetStore as a unique_ptr over a forward declaration, so the
// complete type has to be here, where ~EngineRuntime instantiates its deleter. The unity
// build hid this behind a neighbor's include; the non-unity build is where it shows.
#include <PhosphorShaders/ShaderPresetStore.h>

#include <PhosphorAnimation/AnimationShaderRegistry.h>
#include <PhosphorSurface/SurfaceShaderRegistry.h>

#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/UnifiedLayoutController.h>
#include <PhosphorEngineRuntime/ShortcutManager.h>
#include <PhosphorEngineRuntime/WorkspaceController.h>
#include <PhosphorZoneRendering/ZoneEntryScaffold.h>
#include <PhosphorZoneRendering/ZoneShaderNodeRhi.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplateStore.h>
#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/AutotileConstants.h>
#include <PhosphorTiles/AutotileLayoutSourceFactory.h>
#include <PhosphorTiles/ITileAlgorithmRegistry.h>
#include <PhosphorZones/IZoneLayoutRegistry.h>
#include <PhosphorZones/ZoneDefaults.h> // zone-overlay border bounds, static_asserted below
#include <PhosphorZones/ZonesLayoutSource.h>
#include <PhosphorZones/LayoutComputeService.h>
#include <PhosphorZones/ZoneDetector.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorWorkspaces/ActivityManager.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/CrossSurfaceResolver.h>
#include <PhosphorEngineRuntime/GeometryUtils.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/AnimationBootstrap.h>
#include <PhosphorEngineRuntime/ScreenModeRouter.h>
#include <PhosphorEngineRuntime/ContextResolverWiring.h>

#include <PhosphorContext/ContextResolver.h>
#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/SettingsConfigStore.h>
#include <PhosphorScreens/Swapper.h>
#include <PhosphorScreens/NoOpPanelSource.h>
#include <PhosphorEngineRuntime/ShaderRegistry.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/SettingsService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorEngineRuntime/DragResolver.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRules/ActionParams.h> // MaxGap, static_asserted below
#include <PhosphorEngineRules/ExclusionRules.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleSet.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorFsLoader/IScanStrategy.h>
#include <PhosphorFsLoader/WatchedDirectorySet.h>
#include <PhosphorFsLoader/WatchedFileSet.h>

#include <sys/stat.h>

#include <PhosphorEngineRuntime/EngineFactory.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTiles/ScriptedAlgorithmLoader.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorSnapEngine/SnapState.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorEngineRuntime/ScreenIdResolver.h>
#include <PhosphorEngineRuntime/LayoutBundleBuilder.h>

#include <initializer_list>

namespace PhosphorEngineRuntime {

// Snapping and autotile share one unified gap model: a single innerGap (the
// gap between two adjacent regions — each zone's interior edge insets by
// innerGap/2 so two neighbors leave an innerGap gap, see
// GeometryUtils::applyGapsToZoneGeometry) and a single outerGap (insets the
// content area from the screen edge per side), with one default for each.
// A context gap-override rule must therefore clamp to the same range in both
// modes; these assertions fail the build if the two ranges ever drift apart.
static_assert(Defaults::MaxGap == PhosphorTiles::AutotileDefaults::MaxGap,
              "Snapping and autotile gap clamp ceilings must match — they are the same gap quantity");
static_assert(Defaults::InnerGap == PhosphorTiles::AutotileDefaults::DefaultInnerGap,
              "Snapping and autotile inner-gap defaults must match — they are the same gap quantity");
static_assert(Defaults::OuterGap == PhosphorTiles::AutotileDefaults::DefaultOuterGap,
              "Snapping and autotile outer-gap defaults must match — they are the same gap quantity");
// The rule layer validates a gap payload against its own copy of the ceiling
// and publishes that same number as the rule editor's spin-box max. If it
// drifted above the value the engines clamp to, the editor would offer gaps
// that silently collapse to MaxGap on consumption.
static_assert(static_cast<int>(PhosphorEngineRules::MaxGap) == Defaults::MaxGap,
              "Rule gap ceiling and the placement gap ceiling must match");
// The zone-overlay border bounds are hand-mirrored on the rules side, which
// cannot include PhosphorZones. The daemon sees both, and the drift is silent:
// the rule validator would accept a width the zones-layer consumer then clamps
// away. Values, not symbols, because kMaxOverlayBorderWidth is private to
// phosphor-rules; the descriptor is the public surface that carries them.
static_assert(::PhosphorZones::ZoneDefaults::BorderWidthMax == 10
                  && ::PhosphorZones::ZoneDefaults::BorderRadiusMax == 50,
              "Zone-overlay border bounds moved — update kMaxOverlayBorderWidth / kMaxOverlayBorderRadius "
              "in libs/phosphor-engine-rules/src/descriptors_p.h to match");

namespace {

using FileMistake = SettingsFileNotice::Mistake;

QList<FileMistake> settingsFileMistakes(const QList<Settings::EntryMistake>& entries)
{
    QList<FileMistake> mistakes;
    for (const Settings::EntryMistake& entry : entries) {
        mistakes.append({.reason = entry.reason, .place = {.path = entry.path, .isWhole = !entry.isObject}});
    }
    return mistakes;
}

QList<FileMistake> rulesFileMistakes(const QJsonObject& content, const PhosphorRules::RuleStore& store)
{
    const auto found = store.mistakesIn(content);
    if (!found) {
        return {{.reason = found.error(), .remedy = FileMistake::Remedy::RefuseFile}};
    }
    QList<FileMistake> mistakes;
    for (const PhosphorRules::RuleMistake& mistake : *found) {
        mistakes.append({.reason = mistake.reason,
                         .remedy = mistake.keepsRule ? FileMistake::Remedy::LastVersion : FileMistake::Remedy::LeaveOut,
                         .entry = mistake.source});
    }
    return mistakes;
}

QString reasonOf(const PhosphorZones::WrongSetting& wrong)
{
    using Expected = PhosphorZones::WrongSetting::Expected;
    const QString name = wrong.path.join(u'.');
    switch (wrong.expected) {
    case Expected::Object:
        return ConfigMistakeDetail::mustBeObject(name);
    case Expected::List:
        return ConfigMistakeDetail::mustBeList(name);
    case Expected::Bool:
        return ConfigMistakeDetail::mustBeBool(name);
    case Expected::WholeNumber:
        return ConfigMistakeDetail::mustBeWholeNumber(name);
    case Expected::Number:
        return ConfigMistakeDetail::mustBeNumber(name);
    case Expected::Text:
        return ConfigMistakeDetail::mustBeText(name);
    case Expected::ValidValue:
        break;
    }
    return ConfigMistakeDetail::notValid(name);
}

QList<FileMistake> layoutFileMistakes(const QList<PhosphorZones::WrongSetting>& wrong)
{
    QList<FileMistake> mistakes;
    for (const PhosphorZones::WrongSetting& setting : wrong) {
        mistakes.append({.reason = reasonOf(setting), .place = {.path = setting.path}});
    }
    return mistakes;
}

QList<SettingsFileNotice::Place> placesOf(const QList<PhosphorZones::WrongSetting>& wrong)
{
    QList<SettingsFileNotice::Place> places;
    for (const PhosphorZones::WrongSetting& setting : wrong) {
        places.append({.path = setting.path});
    }
    return places;
}

/// @p written is what the program wrote since the last look at the file. It is empty when it wrote nothing.
bool isOwnWrite(const QJsonObject& content, const QJsonObject& written)
{
    return !written.isEmpty() && content == written;
}

// Debounce interval (ms): coalesce rapid geometry changes (multi-screen, panel editor) into one update.
// Conceptually distinct from DELAYED_PANEL_REQUERY_MS in autotile.cpp (which schedules a
// follow-up panel geometry requery after the debounced update completes).
constexpr int GEOMETRY_UPDATE_DEBOUNCE_MS = 400;

// The limit of PhosphorRules::RuleStore and PhosphorZones::LayoutSettingsStore. They take nothing from a larger file.
constexpr qint64 MAX_STORE_FILE_BYTES = 8 * 1024 * 1024;
} // anonymous namespace

/// The scan of the rules.json watcher. It is the one of PhosphorRules::RuleStoreWatcher, but it can wait.
class EngineRuntime::RulesFileScan final : public PhosphorFsLoader::IScanStrategy
{
public:
    explicit RulesFileScan(EngineRuntime& runtime)
        : m_runtime(runtime)
    {
    }

    QStringList performScan(const QStringList& /*directoriesInScanOrder*/) override
    {
        if (m_runtime.m_fileReloadEnabled) {
            m_runtime.loadRules();
        }
        // Without the file, the watch of the directory reports its creation.
        const QString path = m_runtime.m_ruleStore->filePath();
        return QFileInfo::exists(path) ? QStringList{path} : QStringList{};
    }

private:
    EngineRuntime& m_runtime;
};

EngineRuntime::EngineRuntime(Platform platform, QObject* parent)
    : QObject(parent)
    // Don't pass 'this' as parent for unique_ptr-managed objects.
    // unique_ptr owns lifetime; a Qt parent would double-free.
    , m_configBackend(createDefaultConfigBackend())
    // Unified Rule store — loads rules.json (first written by the host's
    // config migration). The daemon is the primary writer and the RuleAdaptor exposes
    // it, but the file is also written out-of-process (settings app, config
    // import, hand edits), so a watcher below keeps the store current.
    // Declared/constructed before m_layoutManager so the registry can borrow it.
    , m_ruleStore(std::make_unique<PhosphorRules::RuleStore>(ConfigDefaults::rulesFilePath()))
    , m_rulesFileScan(std::make_unique<RulesFileScan>(*this))
    , m_ruleStoreWatcher(std::make_unique<PhosphorFsLoader::WatchedDirectorySet>(*m_rulesFileScan))
    , m_layoutManager(
          std::make_unique<PhosphorZones::LayoutRegistry>(m_ruleStore.get(), ConfigDefaults::layoutsSubdir()))
    , m_layoutComputeService(std::make_unique<PhosphorZones::LayoutComputeService>(nullptr))
    // m_curveRegistry / m_profileRegistry are default-constructed (no
    // init-list entries) and declared after m_layoutComputeService, so the
    // in-class default initialization runs before any consumer below
    // references them.
    // Pass &m_curveRegistry into Settings so its initial load() resolves
    // Profile blobs through the daemon-owned registry. Requires
    // m_curveRegistry to be declared BEFORE m_settings in daemon.h —
    // see the DECLARATION ORDER INVARIANT comment there.
    //
    // Pass m_ruleStore.get() so Settings shares the daemon's single
    // canonical store rather than constructing a second one over the same
    // file. Two stores pointed at rules.json race on disk: each
    // mutator rebuilds its `kept` list from its own stale in-memory
    // snapshot, so the second writer silently drops rules the first writer
    // added. Mirrors the existing LayoutRegistry-via-borrowed-pointer
    // pattern above. Standalone settings / editor processes that have no
    // daemon-owned store pass nullptr and Settings falls back to owning
    // its own.
    // m_zoneDetector before m_settings: see the declaration-order note in
    // daemon.h — reverse-order destruction must outlive the m_settings->this
    // adjacentThresholdChanged lambda that derefs it.
    , m_zoneDetector(std::make_unique<PhosphorZones::ZoneDetector>(nullptr))
    , m_settings(std::make_unique<Settings>(m_configBackend.get(), &m_curveRegistry, m_ruleStore.get(), nullptr))
    , m_configWatcher(std::make_unique<PhosphorFsLoader::WatchedFileSet>())
    , m_windowRegistry(std::make_unique<PhosphorEngine::WindowRegistry>(nullptr))
    , m_physicalScreenSource(std::move(platform.physicalScreens))
    , m_panelSource(platform.panels ? std::move(platform.panels) : std::make_unique<PhosphorScreens::NoOpPanelSource>())
    , m_virtualScreenStore(std::make_unique<SettingsConfigStore>(m_settings.get()))
    , m_screenManager(std::make_unique<PhosphorScreens::ScreenManager>(
          PhosphorScreens::ScreenManager::Config{
              .physicalScreenSource = m_physicalScreenSource.get(),
              .panelSource = m_panelSource.get(),
              .configStore = m_virtualScreenStore.get(),
              .useGeometrySensors = platform.useGeometrySensors,
              // Align the lib's cap with the daemon's source-of-truth (Settings
              // uses ConfigDefaults::maxVirtualScreensPerPhysical() when
              // validating writes). A lower cap here would silently reject
              // configs Settings accepted, leaving Settings ↔ PhosphorScreens::ScreenManager
              // divergent.
              .maxVirtualScreensPerPhysical = ConfigDefaults::maxVirtualScreensPerPhysical(),
          },
          nullptr))
    , m_shaderRegistry(std::make_unique<ShaderRegistry>(nullptr))
    , m_overlayService(std::make_unique<OverlayService>(m_screenManager.get(), m_shaderRegistry.get(),
                                                        &m_profileRegistry, std::move(platform.layerShell),
                                                        std::move(platform.presentation), nullptr))
    , m_virtualDesktopManager(
          std::make_unique<PhosphorWorkspaces::VirtualDesktopManager>(std::move(platform.desktops), nullptr))
    , m_activityManager(std::make_unique<PhosphorWorkspaces::ActivityManager>(std::move(platform.activities), nullptr))
    , m_shortcutManager(std::make_unique<ShortcutManager>(m_settings.get(), nullptr))
{
    if (platform.shortcutBackends) {
        m_shortcutManager->setBackendFactory(std::move(platform.shortcutBackends));
    }
    m_idleSourceFactory = std::move(platform.idleSource);
    m_publishCurveRegistry = std::move(platform.publishCurveRegistry);
    m_liveMinSizeReports = platform.liveMinSizeReports;
    m_modePluginsOverride = std::move(platform.modePlugins);
    m_hostCapabilities = std::move(platform.hostCapabilities);
    m_pluginSearchDirs = std::move(platform.pluginSearchDirs);
    m_appPrivatePluginDir = std::move(platform.appPrivatePluginDir);
    m_discoverModePlugins = platform.discoverModePlugins;
    // Install the layout screen-id resolver before any Daemon-owned machinery
    // starts loading layouts. First-call ensures the once-only install runs
    // exactly once across all Daemon constructions in the process; subsequent
    // Daemons share the already-installed resolver. Moved out of the
    // `QObject((ensureScreenIdResolver(), parent))` comma-operator trick
    // because that idiom reads as an accidental typo.
    ensureScreenIdResolver();

    // Ensure the app config directory exists before arming the file watchers so
    // a fresh profile watches its own directory directly instead of climbing to
    // the XDG config root.
    const QString configDir = QFileInfo(m_settings->configFilePath()).absolutePath();
    if (!configDir.isEmpty()) {
        QDir().mkpath(configDir);
    }

    // Start watching rules.json now that the store has loaded in its
    // constructor. The registration runs one immediate synchronous reload (an
    // idempotent no-op against what the store already holds). From here on an
    // out-of-process edit reaches the store through the same rulesChanged path
    // a D-Bus reloadRules takes, so the rule engines, exclusion slice and
    // reconcile passes all follow it.
    m_ruleStoreWatcher->registerDirectory(QFileInfo(m_ruleStore->filePath()).absolutePath(),
                                          PhosphorFsLoader::LiveReload::On);

    // Watch config.json so out-of-process edits (settings UI saves, imports,
    // hand edits) reload live through reloadPreservingLocalEdits() without a
    // blocking D-Bus reloadSettings() call. Self-writes are echo-suppressed
    // because reloadFromDisk() diffs every property and emits nothing on no-op.
    m_lastConfigStamp = readConfigFileStamp(m_settings->configFilePath());
    connect(m_configWatcher.get(), &PhosphorFsLoader::WatchedFileSet::filesChanged, this,
            &EngineRuntime::onConfigFileChanged);
    connect(m_settings.get(), &Settings::screenRenameFinished, this, &EngineRuntime::onScreenRenameFinished);
    m_configWatcher->setPaths({m_settings->configFilePath()});

    m_configNotice = std::make_unique<SettingsFileNotice>(
        m_settings->configFilePath(),
        SettingsFileNotice::Checks{.mistakes =
                                       [this](const QJsonObject& content) {
                                           return settingsFileMistakes(m_settings->wrongFileEntries(content));
                                       },
                                   .takeOwnWrite =
                                       [this](const QJsonObject& content) {
                                           return isOwnWrite(content, m_settings->takeOwnFileContent());
                                       }});
    m_rulesNotice = std::make_unique<SettingsFileNotice>(
        m_ruleStore->filePath(),
        SettingsFileNotice::Checks{.mistakes =
                                       [this](const QJsonObject& content) {
                                           return rulesFileMistakes(content, *m_ruleStore);
                                       },
                                   .takeOwnWrite =
                                       [this](const QJsonObject& content) {
                                           return isOwnWrite(content, m_ruleStore->takeWrittenDocument());
                                       },
                                   .maxBytes = MAX_STORE_FILE_BYTES});
    // The layout registry reads these two files.
    const QString storeDirectory = QFileInfo(m_ruleStore->filePath()).absolutePath();
    m_layoutSettingsNotice = std::make_unique<SettingsFileNotice>(
        storeDirectory + QStringLiteral("/layout-settings.json"),
        SettingsFileNotice::Checks{.mistakes =
                                       [](const QJsonObject& content) {
                                           return layoutFileMistakes(
                                               PhosphorZones::WrongSetting::inLayoutSettings(content));
                                       },
                                   .takeOwnWrite =
                                       [this](const QJsonObject& content) {
                                           return isOwnWrite(content, m_layoutManager->takeWrittenLayoutSettings());
                                       },
                                   .maxBytes = MAX_STORE_FILE_BYTES});
    m_quickLayoutsNotice = std::make_unique<SettingsFileNotice>(
        storeDirectory + QStringLiteral("/quicklayouts.json"),
        SettingsFileNotice::Checks{.mistakes =
                                       [](const QJsonObject& content) {
                                           return layoutFileMistakes(
                                               PhosphorZones::WrongSetting::inQuickLayouts(content));
                                       },
                                   .takeOwnWrite =
                                       [this](const QJsonObject& content) {
                                           return isOwnWrite(content, m_layoutManager->takeWrittenQuickLayouts());
                                       },
                                   .maxBytes = MAX_STORE_FILE_BYTES});
    connect(m_layoutManager.get(), &PhosphorZones::LayoutRegistry::layoutSettingsFileRead, this,
            [this](const QList<PhosphorZones::WrongSetting>& wrong) {
                if (m_layoutSettingsNotice) {
                    m_layoutSettingsNotice->noteRead(placesOf(wrong));
                }
            });
    connect(m_layoutManager.get(), &PhosphorZones::LayoutRegistry::quickLayoutsFileRead, this,
            [this](const QList<PhosphorZones::WrongSetting>& wrong) {
                if (m_quickLayoutsNotice) {
                    m_quickLayoutsNotice->noteRead(placesOf(wrong));
                }
            });
    forEachFileNotice([this](SettingsFileNotice& notice) {
        connect(&notice, &SettingsFileNotice::mistakeFound, this, &EngineRuntime::settingsFileMistake);
    });

    const auto noteReadOfConfig = [this] {
        const Settings::ReadFile& read = m_settings->lastReadFile();
        if (m_configNotice && !read.isUnreadable) {
            QList<SettingsFileNotice::Place> places;
            for (const Settings::EntryMistake& entry : m_settings->wrongFileEntries(read.content)) {
                places.append({.path = entry.path, .isWhole = !entry.isObject});
            }
            m_configNotice->noteRead(places);
        }
    };
    connect(m_settings.get(), &Settings::configFileRead, this, noteReadOfConfig);
    // Both files were read before. When a hold lasts from the start, the notices do not see that they were good.
    noteReadOfConfig();
    if (!m_ruleStore->loadFailed() && !m_ruleStore->blankFile()) {
        m_rulesNotice->noteRead();
    }

    // Configure geometry update debounce timer
    // This prevents cascading recalculations when multiple geometry changes occur rapidly.
    // Use a longer debounce so KDE panel edit mode exit and other transient
    // changes settle before we recalculate zones and overlay.
    m_geometryUpdateTimer.setSingleShot(true);
    m_geometryUpdateTimer.setInterval(GEOMETRY_UPDATE_DEBOUNCE_MS);
    connect(&m_geometryUpdateTimer, &QTimer::timeout, this, &EngineRuntime::processPendingGeometryUpdates);

    // Wire PhosphorZones::ZoneDetector's adjacency threshold to the settings value. The
    // detector no longer holds an ISettings pointer (it takes just the int)
    // so we mirror the setting here and re-push on change.
    m_zoneDetector->setAdjacentThreshold(m_settings->adjacentThreshold());
    connect(m_settings.get(), &ISettings::adjacentThresholdChanged, this, [this]() {
        m_zoneDetector->setAdjacentThreshold(m_settings->adjacentThreshold());
    });

    // Construct the daemon-owned tile-algorithm registry up front so the
    // layout-source bundle below can bind its autotile source to it. The
    // registry was previously a process-global singleton; per-daemon
    // ownership lets every composition root inject its own instance instead
    // of reaching for a global. The bundled algorithms ship as Luau
    // scripts and are loaded (with user scripts) by ScriptedAlgorithmLoader
    // during init().
    // Pass nullptr as Qt parent: the unique_ptr owns lifetime and the
    // rest of this ctor follows that convention (see comment above on
    // m_layoutManager et al.).
    m_algorithmRegistry = std::make_unique<PhosphorTiles::AlgorithmRegistry>(nullptr);

    // Build the layout sources here (rather than later in init()) because they
    // are thin wrappers — no I/O, no signal hookup — and consumers can ask for
    // layoutSource() any time after Daemon is constructed.  Population happens
    // lazily on first availableLayouts() call: the layout manager has loaded
    // from disk by then, and the algorithm registry is populated by
    // ScriptedAlgorithmLoader during init().
    //
    // Auto-discovery pattern: every provider library that links into
    // this process registers a builder in its static-init block. The
    // daemon just publishes the registries it owns into the
    // FactoryContext and calls buildFromRegistered (both steps are
    // wrapped in buildStandardLayoutSourceBundle — shared with editor
    // + settings so service additions touch one helper rather than
    // three near-identical blocks). Adding a new engine library is
    // purely a library-side change — the scrolling engine landed this
    // way — and daemon source only edits if the new engine demands a
    // service the daemon doesn't already publish here. ZonesLayoutSource and
    // AutotileLayoutSource both self-wire to their registry's
    // ILayoutSourceRegistry::contentsChanged signal, so no manual
    // bridging is required after build.
    // The native scrolling-template store is created here (before the
    // bundle build so the template provider registers) and injected into
    // the registry in initServices.
    m_scrollingTemplateStore =
        std::make_unique<PhosphorZones::ScrollingTemplateStore>(ConfigDefaults::scrollingTemplatesSubdir());
    m_scrollingTemplateStore->loadTemplates();
    buildStandardLayoutSourceBundle(m_layoutSources, m_layoutManager.get(), m_algorithmRegistry.get(),
                                    m_scrollingTemplateStore.get());
    // Cache the bundle's autotile source once so the three wiring sites that
    // need it (LayoutService, OverlayService, UnifiedLayoutController) don't
    // each re-call source(QStringLiteral("autotile"))
    // (one literal typo away from silently breaking preview-cache reuse).
    m_autotileLayoutSource = m_layoutSources.source(PhosphorTiles::autotileLayoutSourceName());

    // Wire Settings::animationProfile into PhosphorProfileRegistry so
    // QML `PhosphorMotionAnimation { profile: … }` resolves to the
    // user's active animation settings and live-updates on edit.
    // Also populates the registry from user-authored JSON files under
    // the suite's XDG namespace (consumer-agnostic loader
    // delegates directory walking to phosphor-fsloader).
    //
    // setupAnimationProfiles() also wires the daemon-owned
    // CurveRegistry into PhosphorCurve's QML static helper. Publication
    // of the static registry pointer is deferred into that function so
    // every QML observer sees the curves-loaded and profiles-loaded
    // states land together, rather than the static going live against
    // an empty registry for the brief window before loaders run.
    setupAnimationProfiles();
}

QList<std::shared_ptr<PhosphorEngine::IPlacementModePlugin>> EngineRuntime::defaultBuiltInModePlugins()
{
    return PhosphorEngineRuntime::defaultBuiltInModePlugins();
}

QList<PhosphorEngine::PlacementEngineBase*> EngineRuntime::registeredEngines() const
{
    return m_modeRegistry ? m_modeRegistry->engines() : QList<PhosphorEngine::PlacementEngineBase*>{};
}

QList<PhosphorEngine::PlacementEngineBase*> EngineRuntime::nonFallbackEngines() const
{
    return m_modeRegistry ? m_modeRegistry->nonFallbackEngines() : QList<PhosphorEngine::PlacementEngineBase*>{};
}

EngineRuntime::~EngineRuntime()
{
    stop();
    // ~OverlayService runs an event loop to delete its surfaces. The settings can have a read in the queue then, which
    // the save in stop() asked for after another program converted them. Its signals would reach services that are
    // already gone. A blocked object still emits destroyed().
    for (QObject* const sender :
         std::initializer_list<QObject*>{m_settings.get(), m_ruleStore.get(), m_layoutManager.get()}) {
        if (sender) {
            sender->blockSignals(true);
        }
    }
}

bool EngineRuntime::init()
{
    // Settings constructor already calls load(); avoid duplicate load

    // init() decomposes into ordered phase methods (definitions split across
    // daemon/shader_warmup.cpp, daemon/animation_profiles.cpp,
    // daemon/init_services.cpp, daemon/init_adaptors.cpp,
    // daemon/init_engines.cpp, daemon/init_service_wiring.cpp). The call order
    // below is byte-order faithful to the former monolithic init() and MUST NOT
    // be reordered — later phases borrow members the earlier phases construct
    // and wire.
    // Both shader registries live here rather than in the ctor because stop()
    // resets them: a stop() -> init() -> start() cycle would otherwise leave
    // them null for the rest of the process, with the overlay service's
    // borrows permanently null and every warm bake silently skipped. They must
    // precede setupShaderWarmBakes(), which borrows both.
    setupAnimationShaderEffects();
    setupSurfaceShaderEffects();
    // After both, because it seeds pack-declared presets from what those
    // registries have already discovered rather than waiting on a reload.
    setupShaderPresets();
    setupShaderWarmBakes();
    // MUST stay after setupShaderPresets(): this phase hands the settings
    // object to the overlay service, whose setSettings() is what first applies
    // the animation shader tree, resolving each profile through the preset
    // registry. The ctor-time pass runs with that registry null and an empty
    // tree, so this call is the only one that lands a preset-carrying assignment
    // at startup. Swap the two and animation presets silently do not apply until
    // the user's first tree edit.
    initLayoutAndSettingsWiring();
    initCoreAdaptors();
    initEnginesAndWiring();
    initServiceWiring();
    return true;
}

void EngineRuntime::prepareForSleep(bool goingToSleep)
{
    if (m_overlayService) {
        m_overlayService->prepareForSleep(goingToSleep);
    }
}

bool EngineRuntime::isLayoutComputeIdle() const
{
    return !m_layoutComputeService || m_layoutComputeService->isIdle();
}

void EngineRuntime::setConfigWatchDebounceForTest(int ms)
{
    forEachFileNotice([ms](SettingsFileNotice& notice) {
        notice.setDebounceInterval(ms);
    });
    if (m_configWatcher) {
        m_configWatcher->setDebounceInterval(ms);
    }
}

EngineRuntime::ConfigFileStamp EngineRuntime::readConfigFileStamp(const QString& path)
{
    ConfigFileStamp stamp;
    if (path.isEmpty()) {
        return stamp;
    }
    struct stat st{};
    const QByteArray nativePath = QFile::encodeName(path);
    if (::stat(nativePath.constData(), &st) != 0) {
        return stamp;
    }
    stamp.exists = true;
    stamp.dev = static_cast<quint64>(st.st_dev);
    stamp.inode = static_cast<quint64>(st.st_ino);
    stamp.size = static_cast<qint64>(st.st_size);
    stamp.mtimeSec = static_cast<qint64>(st.st_mtim.tv_sec);
    stamp.mtimeNsec = static_cast<qint64>(st.st_mtim.tv_nsec);
    return stamp;
}

void EngineRuntime::onConfigFileChanged(const QStringList& paths)
{
    Q_UNUSED(paths)
    if (m_fileReloadEnabled) {
        reloadConfigFile();
    }
}

void EngineRuntime::setFileReloadEnabled(bool enabled)
{
    // During the rename of a screen, a part of the state has the new identifier and a part the old one.
    m_releaseAfterRename = enabled && !m_fileReloadEnabled && m_settings && m_settings->isScreenRenaming();
    if (m_fileReloadEnabled == enabled || m_releaseAfterRename) {
        return;
    }
    // The watchers stay and only their reads wait, so a slot of a reload can call this.
    m_fileReloadEnabled = enabled;
    forEachFileNotice([enabled](SettingsFileNotice& notice) {
        notice.setFollowing(enabled);
    });
    if (enabled) {
        readChangedFiles(/*onlyWhileEnabled=*/true);
        return;
    }
    // The release reads the settings anyway.
    m_pendingConfigReload = false;
    m_layoutManager->setReloadHeld(true);
    m_scrollingTemplateStore->setReloadHeld(true);
    if (m_scriptedAlgorithmLoader) {
        m_scriptedAlgorithmLoader->setReloadHeld(true);
    }
}

void EngineRuntime::setFileMessagesHeld(bool held)
{
    forEachFileNotice([held](SettingsFileNotice& notice) {
        notice.setHeld(held);
    });
}

void EngineRuntime::loadRules()
{
    m_ruleStore->load();
    if (m_rulesNotice && !m_ruleStore->loadFailed() && !m_ruleStore->blankFile()) {
        m_rulesNotice->noteRead();
    }
}

void EngineRuntime::forEachFileNotice(const std::function<void(SettingsFileNotice&)>& change)
{
    // stop() ends them.
    for (SettingsFileNotice* const notice :
         {m_configNotice.get(), m_rulesNotice.get(), m_layoutSettingsNotice.get(), m_quickLayoutsNotice.get()}) {
        if (notice) {
            change(*notice);
        }
    }
}

void EngineRuntime::reloadChangedFiles()
{
    if (m_settings && m_settings->isScreenRenaming()) {
        m_readAfterRename = true;
        return;
    }
    forEachFileNotice([](SettingsFileNotice& notice) {
        notice.checkOnce();
    });
    readChangedFiles(/*onlyWhileEnabled=*/false);
}

void EngineRuntime::readChangedFiles(bool onlyWhileEnabled)
{
    // A slot of a step can turn the reload off again.
    const auto goesOn = [this, onlyWhileEnabled] {
        return !m_shuttingDown && (m_fileReloadEnabled || !onlyWhileEnabled);
    };
    // Each kind stays held until its own read, so that a slot of an earlier step finds it as one that waits.
    // The settings name algorithms, layouts and templates. The rules name those and virtual screens.
    if (goesOn() && m_scriptedAlgorithmLoader) {
        m_scriptedAlgorithmLoader->setReloadHeld(!m_fileReloadEnabled);
        m_scriptedAlgorithmLoader->scanAndRegister();
    }
    if (goesOn()) {
        m_scrollingTemplateStore->setReloadHeld(!m_fileReloadEnabled);
        m_scrollingTemplateStore->reloadChangedFiles();
    }
    if (goesOn()) {
        m_layoutManager->setReloadHeld(!m_fileReloadEnabled);
        m_layoutManager->reloadChangedFiles(/*onlyWhileReleased=*/onlyWhileEnabled);
    }
    if (goesOn()) {
        reloadConfigFile();
    }
    if (goesOn()) {
        loadRules();
    }
}

void EngineRuntime::reloadConfigFile()
{
    if (m_shuttingDown || !m_settings) {
        return;
    }
    if (m_settings->isScreenRenaming()) {
        // Never drop a config reload arriving mid-rename: defer it and flush
        // as soon as Settings::endScreenRename() completes.
        m_pendingConfigReload = true;
        return;
    }
    m_pendingConfigReload = false;
    // Capture the stamp before reloading so a concurrent write that lands
    // during reloadPreservingLocalEdits() stays visible on the next check.
    m_lastConfigStamp = readConfigFileStamp(m_settings->configFilePath());
    m_settings->reloadPreservingLocalEdits();
}

void EngineRuntime::onScreenRenameFinished()
{
    const bool read = std::exchange(m_readAfterRename, false);
    if (std::exchange(m_releaseAfterRename, false)) {
        setFileReloadEnabled(true);
    } else if (read) {
        reloadChangedFiles();
    }
    if (!m_pendingConfigReload || m_shuttingDown || !m_settings || m_settings->isScreenRenaming()) {
        return;
    }
    m_pendingConfigReload = false;
    m_lastConfigStamp = readConfigFileStamp(m_settings->configFilePath());
    m_settings->reloadPreservingLocalEdits();
}

void EngineRuntime::syncConfigBeforeRuleReconcile()
{
    if (m_shuttingDown || !m_settings) {
        return;
    }
    const ConfigFileStamp currentStamp = readConfigFileStamp(m_settings->configFilePath());
    const bool diskChanged = m_fileReloadEnabled && currentStamp != m_lastConfigStamp;
    if (!m_pendingConfigReload && !diskChanged) {
        return;
    }
    if (m_settings->isScreenRenaming()) {
        m_pendingConfigReload = true;
        return;
    }
    m_pendingConfigReload = false;
    m_lastConfigStamp = currentStamp;
    m_settings->reloadPreservingLocalEdits();
}

} // namespace PhosphorEngineRuntime
