# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# Phosphor engine libraries: the window-placement engines (snap, tile,
# scroll), their zone, tiling-algorithm and workspace models, placement state,
# the zone overlays and the engine runtime a host embeds. They build on
# phosphor-libs.
#
# Two ways in:
#
#   * On its own. cmake --workflow --preset dev configures, builds and tests
#     every library here. phosphor-libs comes from the commit
#     cmake/PhosphorEngineLibsDependencies.cmake pins, fetched with CPM, or from
#     a local checkout with -DCPM_phosphor-libs_SOURCE=<dir>.
#   * As a subproject of an app. The app pins one commit of this repository
#     and adds it with CPM after phosphor-libs, so the app's phosphor-libs pin
#     wins and this tree fetches nothing of its own. CPM's
#     -DCPM_phosphor-engine-libs_SOURCE=<dir> builds a local checkout instead.
#
# As a subproject the app's top level has already set up ECM, the KDE settings,
# Qt and the compile definitions below. Each of those steps here is either
# idempotent or runs only at the top level, so the app's settings are the ones
# in force.
#
# Each library keeps its own CMakeLists, project() metadata and find_package
# config, so it still configures alone from its own directory. Add new
# libraries under libs/ following the phosphor-<name> convention.

# 3.24: phosphor-design, which the tests build from phosphor-components, asks
# for it. The presets (CMakePresets.json) need 3.25.
cmake_minimum_required(VERSION 3.24)

project(PhosphorEngineLibs VERSION 0.3.0 LANGUAGES C CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(PHOSPHOR_ENGINE_LIBS_TOP_LEVEL ON)
else()
    set(PHOSPHOR_ENGINE_LIBS_TOP_LEVEL OFF)
endif()

# ═══════════════════════════════════════════════════════════════════════════════
# Top-level setup. Skipped as a subproject, where the app has done it.
# ═══════════════════════════════════════════════════════════════════════════════

if(PHOSPHOR_ENGINE_LIBS_TOP_LEVEL)
    set(CMAKE_CXX_STANDARD 23)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_AUTOMOC ON)
    set(CMAKE_AUTORCC ON)
    set(CMAKE_AUTOUIC ON)
    set(CMAKE_AUTOMOC_PARALLEL_ENABLED ON)

    option(CMAKE_UNITY_BUILD "Enable unity builds for faster compilation" ON)
    set(CMAKE_UNITY_BUILD_BATCH_SIZE 16 CACHE STRING "Number of sources per unity batch")
    option(ENABLE_PCH "Share one precompiled header across the test targets" ON)

    find_program(CCACHE_PROGRAM ccache)
    if(CCACHE_PROGRAM)
        set(CMAKE_CXX_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
        set(CMAKE_C_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
    endif()

    set(QT_MIN_VERSION "6.11.0")
    set(KF_MIN_VERSION "6.26.0")

    find_package(ECM ${KF_MIN_VERSION} REQUIRED NO_MODULE)
    set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH})

    # Must come before KDECMakeSettings, which includes CTest and locks
    # BUILD_TESTING into the cache as ON.
    option(BUILD_TESTING "Build the test suite" OFF)

    include(KDEInstallDirs)
    include(KDECMakeSettings)
    include(KDECompilerSettings NO_POLICY_SCOPE)
    include(FeatureSummary)

    # Makes the Qt6 string-literal rule a compile error rather than a
    # convention: no implicit const char* to QString.
    add_compile_definitions(QT_NO_CAST_FROM_ASCII)

    include(KDEClangFormat)
    file(GLOB_RECURSE PHOSPHOR_ENGINE_LIBS_CLANG_FORMAT_FILES
        ${CMAKE_CURRENT_SOURCE_DIR}/libs/*.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/libs/*.h
        ${CMAKE_CURRENT_SOURCE_DIR}/libs/*.hpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tools/*.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tools/*.h
    )
    kde_clang_format(${PHOSPHOR_ENGINE_LIBS_CLANG_FORMAT_FILES})
endif()

# A client that talks to the placement host over IPC needs only the placement
# IPC client types and the rule, zone and engine primitives. This option skips
# the host runtime, settings control module, shader pack validator and bundled
# data files. Client packages then avoid file conflicts with host packages.
option(PHOSPHOR_ENGINE_LIBS_CLIENT_ONLY
    "Build only the placement IPC client and rule/zone/engine primitives" OFF)

# The libraries' tests build only in this repository's own build, or in a
# library configured on its own. An app or the workspace superbuild that adds
# the tree never builds them: each repository runs only its own tests.
if(BUILD_TESTING AND PHOSPHOR_ENGINE_LIBS_TOP_LEVEL AND NOT PHOSPHOR_ENGINE_LIBS_CLIENT_ONLY)
    set(PHOSPHOR_ENGINE_LIBS_TESTS ON)
else()
    set(PHOSPHOR_ENGINE_LIBS_TESTS OFF)
endif()

# ═══════════════════════════════════════════════════════════════════════════════
# Shared lookups. find_package is idempotent, so these also run as a subproject.
# ═══════════════════════════════════════════════════════════════════════════════
# At this scope, before phosphor-libs is added. An IMPORTED target belongs to the
# directory that found it, and phosphor-libs' own top level, which repeats these
# lookups, is a subdirectory here: the targets it found there (Qt's private
# modules) would be invisible to the libraries below.

if(NOT DEFINED QT_MIN_VERSION)
    set(QT_MIN_VERSION "6.11.0")
endif()

if(PHOSPHOR_ENGINE_LIBS_CLIENT_ONLY)
    find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS
        Core
        Gui
    )
else()
    find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS
        Concurrent
        Core
        DBus
        Gui
        Qml
        Quick
        QuickControls2
        ShaderTools
        Svg
        WaylandClient
        Widgets
    )

    qt_policy(SET QTP0001 NEW)
    qt_policy(SET QTP0004 NEW)

    # The private Qt modules the libraries use (QRhi for the zone overlays, the
    # Wayland QPA plugin through phosphor-libs). Looked up here, once, so each
    # IMPORTED target is visible to every library and consumer.
    # Some distros (Fedora) create these targets inside the public module's
    # Config file instead of shipping standalone ones, hence the TARGET checks.
    foreach(_phosphor_private GuiPrivate ShaderToolsPrivate WaylandClientPrivate)
        if(NOT TARGET Qt6::${_phosphor_private})
            find_package(Qt6${_phosphor_private} CONFIG REQUIRED)
        endif()
    endforeach()
endif()

# ═══════════════════════════════════════════════════════════════════════════════
# phosphor-libs
# ═══════════════════════════════════════════════════════════════════════════════
# The libraries every engine library links. Added first, so each find_package
# below resolves to its in-tree target.

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/PhosphorEngineLibsDependencies.cmake")
phosphor_engine_libs_add_phosphor_libs()

# The shared test helpers (PhosphorTestIsolation, PhosphorTestPch) live in
# phosphor-libs, reachable by name from here on.
list(APPEND CMAKE_MODULE_PATH "${PHOSPHOR_LIBS_CMAKE_DIR}")

# ═══════════════════════════════════════════════════════════════════════════════
# Libraries
# ═══════════════════════════════════════════════════════════════════════════════
#
# Declaration order matters where a library find_package()s a sibling: the
# in-tree target must exist before the consumer configures, or the lookup
# resolves a stale installed copy. Everything these link from phosphor-libs
# (identity, protocol, layout-api, geometry, screens, rules, config, registry,
# scripting, rendering, shaders, animation, layer, overlay, surfaces) is
# declared by the time it is added above.

# The shader packs, for the tests of phosphor-pack-validate, which build their
# fixture packs on the shared contracts, and of the placement settings, which
# read the real packs. Test data only, so fetched only when this repository's
# tests are built, and before the libraries, so their tests can read it.
# The tests also build Phosphor.Design and Phosphor.Components from
# phosphor-components, which the pages and overlays import from the host, so
# every QML test resolves them. EXCLUDE_FROM_ALL keeps them out of install.
if(PHOSPHOR_ENGINE_LIBS_TESTS)
    phosphor_engine_libs_fetch_test_dependency(phosphor-shader-packs)
    include("${phosphor-shader-packs_SOURCE_DIR}/cmake/PhosphorShaderPacks.cmake")
    phosphor_engine_libs_fetch_test_dependency(phosphor-components)
    set(PHOSPHOR_COMPONENTS_TESTS OFF)
    set(PHOSPHOR_COMPONENTS_QML_INSTALL OFF)
    if(NOT TARGET PhosphorDesignQmlplugin)
        add_subdirectory("${phosphor-components_SOURCE_DIR}/libs/phosphor-design"
            "${CMAKE_BINARY_DIR}/_deps/phosphor-components-build/libs/phosphor-design"
            EXCLUDE_FROM_ALL)
    endif()
    if(NOT TARGET PhosphorStyleQmlplugin)
        add_subdirectory("${phosphor-components_SOURCE_DIR}/libs/phosphor-style"
            "${CMAKE_BINARY_DIR}/_deps/phosphor-components-build/libs/phosphor-style"
            EXCLUDE_FROM_ALL)
    endif()
    if(NOT TARGET PhosphorSettingsQmlplugin)
        add_subdirectory("${phosphor-components_SOURCE_DIR}/libs/phosphor-settings"
            "${CMAKE_BINARY_DIR}/_deps/phosphor-components-build/libs/phosphor-settings"
            EXCLUDE_FROM_ALL)
    endif()
    if(NOT TARGET PhosphorComponentsQmlplugin)
        add_subdirectory("${phosphor-components_SOURCE_DIR}/libs/phosphor-components"
            "${CMAKE_BINARY_DIR}/_deps/phosphor-components-build/libs/phosphor-components"
            EXCLUDE_FROM_ALL)
    endif()
endif()

if(PHOSPHOR_ENGINE_LIBS_CLIENT_ONLY)
    add_subdirectory(libs/phosphor-engine-rules)     # rule action vocabulary used by phosphor-zones
    add_subdirectory(libs/phosphor-zones)            # zone primitives + scrolling templates
    add_subdirectory(libs/phosphor-engine)           # unified placement engine contracts
    add_subdirectory(libs/phosphor-placement-ipc)    # client-only placement IPC types and names
else()
    set(PHOSPHOR_PLACEMENT_ENGINE_PLUGIN_OUTPUT_DIR "${CMAKE_BINARY_DIR}/plugins/placement-engine" CACHE INTERNAL "")
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/PhosphorPlacementModePlugin.cmake")

    add_subdirectory(libs/phosphor-engine-rules)     # the rule action vocabulary of the engines and their host (depends on phosphor-rules only)
    add_subdirectory(libs/phosphor-zones)            # zone primitives + LayoutManager (depends on phosphor-config IBackend, phosphor-screens ScreenIdentity)
    add_subdirectory(libs/phosphor-context-resolver) # frozen-snapshot per-screen mode + disable/lock cascade façade (depends on phosphor-zones for AssignmentEntry::Mode)
    add_subdirectory(libs/phosphor-tiles)            # auto-tiling algorithm primitives (TilingAlgorithm, AlgorithmRegistry, SplitTree)
    # phosphor-workspaces links PhosphorEngine, and the engines link both, so
    # these stay in this order.
    add_subdirectory(libs/phosphor-engine)           # unified placement engine contracts + window registry (SHARED lib)
    add_subdirectory(libs/phosphor-workspaces)       # virtual desktop / workspace management
    add_subdirectory(libs/phosphor-tile-engine)      # autotile placement engine (IAutotileSettings + engine code)
    add_subdirectory(libs/phosphor-snap-engine)      # zone-based snap placement engine
    add_subdirectory(libs/phosphor-scroll-engine)    # niri-style scrolling placement engine (strip model + engine)
    add_subdirectory(libs/phosphor-placement)        # window placement state tracking
    add_subdirectory(libs/phosphor-zone-rendering)   # zone overlays drawn with shader packs (ZoneShaderItem) - depends on rendering/shaders/zones
    add_subdirectory(libs/phosphor-engine-runtime)   # the placement engine runtime a host embeds - depends on the engines, zones, screens, config, animation, layer/overlay/surfaces and zone rendering
    add_subdirectory(libs/phosphor-placement-ipc)    # the placement engine on a phosphor-ipc socket (depends on phosphor-engine-runtime and phosphor-ipc)
    add_subdirectory(libs/phosphor-placement-control-core) # shared host resolution, IPC client, watcher and session core for placement control modules
    add_subdirectory(libs/phosphor-placement-settings) # the code of the placement settings control module (depends on the engine runtime and zone rendering)

    add_subdirectory(tools/phosphor-pack-validate)   # the shader pack checker - depends on zone rendering, surface, animation, pointer and shaders
endif()

# ═══════════════════════════════════════════════════════════════════════════════
# Data
# ═══════════════════════════════════════════════════════════════════════════════
# The data the engines load: the snapping layouts, the Luau tiling algorithms
# and the scrolling templates. They install under the suite folder, where the
# engine runtime finds them through XDG_DATA_DIRS whichever host embeds it. The
# rules run as a subproject too, so an app that adds this tree ships them.
# PHOSPHOR_ENGINE_LIBS_DATA_DIR names the source tree, for an app's tests and
# checks that read the bundled files.

set(PHOSPHOR_ENGINE_LIBS_CMAKE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/cmake" CACHE INTERNAL "")
set(PHOSPHOR_ENGINE_LIBS_DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/data" CACHE INTERNAL "")

if(NOT PHOSPHOR_ENGINE_LIBS_CLIENT_ONLY)
    include("${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorSuite.cmake")
    if(NOT DEFINED KDE_INSTALL_DATADIR)
        include(GNUInstallDirs)
        set(KDE_INSTALL_DATADIR ${CMAKE_INSTALL_DATAROOTDIR})
    endif()

    install(DIRECTORY data/layouts/
        DESTINATION ${KDE_INSTALL_DATADIR}/${PHOSPHOR_SUITE_DIRECTORY_NAME}/layouts
        FILES_MATCHING PATTERN "*.json"
    )
    install(DIRECTORY data/scrolling-templates/
        DESTINATION ${KDE_INSTALL_DATADIR}/${PHOSPHOR_SUITE_DIRECTORY_NAME}/scrolling-templates
        FILES_MATCHING PATTERN "*.json"
    )
    install(DIRECTORY data/algorithms/
        DESTINATION ${KDE_INSTALL_DATADIR}/${PHOSPHOR_SUITE_DIRECTORY_NAME}/algorithms
        FILES_MATCHING PATTERN "*.luau"
    )
endif()

# ═══════════════════════════════════════════════════════════════════════════════
# Firewalls
# ═══════════════════════════════════════════════════════════════════════════════
#
# cmake/PhosphorEngineFirewalls.cmake holds the rules and their reasons. Each
# check runs at the end of the top-level directory, so it also sees a link
# that an app adds to a library of this tree, and it fails for a list entry
# that matches no target: a stale name would guard nothing. tests/firewalls
# shows that each one fails the configure.

include("${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorLinkFirewall.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/PhosphorEngineFirewalls.cmake")

# The engine libraries, which must not reach Qt6::Qml or Qt6::Quick anywhere
# in their link closure. Add a new engine library here.
if(PHOSPHOR_ENGINE_LIBS_CLIENT_ONLY)
    set(PHOSPHOR_ENGINE_TARGETS
        PhosphorEngineRules
        PhosphorZones
        PhosphorEngine
        PhosphorPlacementIpc
    )
    phosphor_engine_qml_firewall(${PHOSPHOR_ENGINE_TARGETS})
else()
    set(PHOSPHOR_ENGINE_TARGETS
        PhosphorZones
        PhosphorSnapEngine
        PhosphorSnapModePlugin
        PhosphorTileEngine
        PhosphorAutotileModePlugin
        PhosphorScrollEngine
        PhosphorScrollModePlugin
        PhosphorEngine
        PhosphorWorkspaces
        PhosphorWorkspacesPlasma
        PhosphorPlacement
        PhosphorPlacementIpc
        PhosphorPlacementIpcBridge
    )
    phosphor_engine_qml_firewall(${PHOSPHOR_ENGINE_TARGETS})

    # The libraries that a settings module plugin may build on: the settings
    # models of the engine runtime and the zone rendering of their previews. They
    # must not reach a target or an include directory of the app that adds this
    # tree. Add the target of each settings module plugin of this tree here.
    set(PHOSPHOR_PLACEMENT_MODULE_TARGETS
        PhosphorEngineRuntime
        PhosphorZoneRendering
        PhosphorPlacementControlCore
        PhosphorPlacementSettings
        PhosphorPlacementSettingsModule
        PhosphorPlacementSnapping
        PhosphorPlacementSnappingModule
        PhosphorPlacementTiling
        PhosphorPlacementTilingModule
        PhosphorPlacementScrolling
        PhosphorPlacementScrollingModule
    )
    if(TARGET PhosphorZoneRenderingQmlShared)
        list(APPEND PHOSPHOR_PLACEMENT_MODULE_TARGETS PhosphorZoneRenderingQmlShared)
    endif()
    phosphor_placement_module_firewall(${PHOSPHOR_PLACEMENT_MODULE_TARGETS})
endif()

if(PHOSPHOR_ENGINE_LIBS_TESTS)
    add_subdirectory(tests/firewalls)
    add_subdirectory(tests/mode-plugins)
endif()

# ═══════════════════════════════════════════════════════════════════════════════
# Top-level finish
# ═══════════════════════════════════════════════════════════════════════════════

if(PHOSPHOR_ENGINE_LIBS_TOP_LEVEL)
    # One precompiled header shared by every test target, phosphor-libs' as
    # well. An app that adds this tree makes the same call itself.
    if(PHOSPHOR_ENGINE_LIBS_TESTS AND ENABLE_PCH)
        include(PhosphorTestPch)
        phosphor_share_test_pch()
    endif()

    # Every test of this tree runs with the test isolation of phosphor-libs.
    # Last, so that it sees every test.
    if(PHOSPHOR_ENGINE_LIBS_TESTS)
        include(PhosphorTestIsolation)
        phosphor_check_test_isolation()
        # Link the QML runtime fixes of an app's main() into each test program
        # that can create a QML engine.
        include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/PhosphorEngineLibsTestQmlRuntime.cmake")
        phosphor_engine_libs_apply_test_qml_runtime_fixes()
    endif()

    feature_summary(WHAT REQUIRED_PACKAGES_FOUND REQUIRED_PACKAGES_NOT_FOUND
                         OPTIONAL_PACKAGES_FOUND OPTIONAL_PACKAGES_NOT_FOUND
                    FATAL_ON_MISSING_REQUIRED_PACKAGES)
endif()
