# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# PhosphorContextResolver — frozen-snapshot effective-value + gate cascade.
#
# Wraps the four interlocking sources every Phosphor consumer currently
# stitches by hand (mode router + virtual-desktop + activity + disable/lock
# settings) into a single `ContextHandle` snapshot + `IContextResolver`
# façade. The open-coded `(modeFor(screenId) → currentDesktop()
# → currentActivity() → isContextDisabled(mode, …) → isContextLocked(…))`
# chains across the daemon and the D-Bus adaptors collapse to one resolver
# call per site, and adding a new override axis (per-application,
# per-window-type, future per-mode "scrolling" leaf) gains one resolver
# method instead of a fan-out sweep. The KWin effect does NOT consume
# this library — effect-side state has no disable/lock cascade.
#
# This library does NOT own any QObject / QML / D-Bus surface — those belong
# to the higher-level GPL settings app and adaptors. It also does NOT
# implement rule evaluation — that stays in PhosphorRules.
#
# Dependency surface: Qt6::Core only (no Qt6::Gui), PhosphorLayoutApi
# (PUBLIC, because ModeId helpers are used in public headers), and
# PhosphorZones (PUBLIC, because AssignmentEntry::Mode leaks through the API).
# The library is LGPL so GPL daemons / effects can link without inheriting GPL.

cmake_minimum_required(VERSION 3.20)

set(PHOSPHORCONTEXTRESOLVER_VERSION "0.1.0")

# The Qt floor this library requires AND advertises in its generated
# PhosphorContextResolverConfig.cmake. Taken from the top-level QT_MIN_VERSION when built in-tree so
# the two cannot drift, with its own value for a STANDALONE build, where that
# variable does not exist. The fallback is not optional: the Config template
# substitutes this, and an undefined variable expands to nothing and ships a config
# whose find_dependency(Qt6 ...) carries no version floor at all.
if(DEFINED QT_MIN_VERSION)
    set(PHOSPHORCONTEXTRESOLVER_QT_MIN ${QT_MIN_VERSION})
else()
    set(PHOSPHORCONTEXTRESOLVER_QT_MIN "6.11.0")
endif()

if(NOT PROJECT_VERSION)
    project(PhosphorContextResolver VERSION ${PHOSPHORCONTEXTRESOLVER_VERSION} LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 23)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_AUTOMOC ON)
endif()

include(GenerateExportHeader)

# ═══════════════════════════════════════════════════════════════════════════════
# Dependencies
# ═══════════════════════════════════════════════════════════════════════════════

# Core only — no Gui. The resolver is consumed by the daemon (which already
# links Qt6::Gui) but should never force a transitively-Gui link on future
# headless consumers (CLI tooling, daemon-side preview rendering).
find_package(Qt6 ${PHOSPHORCONTEXTRESOLVER_QT_MIN} REQUIRED COMPONENTS Core)

if(NOT TARGET PhosphorLayoutApi::PhosphorLayoutApi)
    find_package(PhosphorLayoutApi CONFIG REQUIRED)
endif()

# PhosphorZones supplies AssignmentEntry::Mode which the resolver's public
# headers surface (every gate query takes a Mode). PUBLIC because the type
# leaks through the API. Found via the in-tree subdirectory in Phosphor builds;
# falls back to find_package when this library is consumed standalone.
if(NOT TARGET PhosphorZones::PhosphorZones)
    find_package(PhosphorZones CONFIG REQUIRED)
endif()

# ═══════════════════════════════════════════════════════════════════════════════
# Library
# ═══════════════════════════════════════════════════════════════════════════════

set(phosphorcontextresolver_public_HDRS
    include/PhosphorContext/PhosphorContext.h
    include/PhosphorContext/ContextHandle.h
    include/PhosphorContext/DisabledReason.h
    include/PhosphorContext/IContextInputs.h
    include/PhosphorContext/IContextResolver.h
    include/PhosphorContext/ContextResolver.h
)

set(phosphorcontextresolver_SRCS
    src/contextresolver.cpp
)

if(NOT COMMAND phosphor_install_targets)
    # Configured on its own: the install functions come with phosphor-libs.
    find_package(PhosphorPaths REQUIRED)
endif()
add_library(PhosphorContextResolver SHARED
    ${phosphorcontextresolver_public_HDRS}
    ${phosphorcontextresolver_SRCS}
)

add_library(PhosphorContextResolver::PhosphorContextResolver ALIAS PhosphorContextResolver)

generate_export_header(PhosphorContextResolver
    EXPORT_FILE_NAME ${CMAKE_CURRENT_BINARY_DIR}/phosphorcontextresolver_export.h
    EXPORT_MACRO_NAME PHOSPHORCONTEXTRESOLVER_EXPORT
)

if(NOT DEFINED KDE_INSTALL_INCLUDEDIR)
    include(GNUInstallDirs)
    set(KDE_INSTALL_INCLUDEDIR ${CMAKE_INSTALL_INCLUDEDIR})
endif()

target_include_directories(PhosphorContextResolver
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}>
        $<INSTALL_INTERFACE:${KDE_INSTALL_INCLUDEDIR}>
)

target_compile_features(PhosphorContextResolver PUBLIC cxx_std_23)

target_link_libraries(PhosphorContextResolver
    PUBLIC
        Qt6::Core
        PhosphorLayoutApi::PhosphorLayoutApi
        # AssignmentEntry::Mode is a PUBLIC API parameter on every gate
        # query. Consumers including any IContextResolver method must see
        # the enum.
        PhosphorZones::PhosphorZones
)

set_target_properties(PhosphorContextResolver PROPERTIES
    VERSION ${PHOSPHORCONTEXTRESOLVER_VERSION}
    SOVERSION 0
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    UNITY_BUILD OFF
)

# ═══════════════════════════════════════════════════════════════════════════════
# Tests
# ═══════════════════════════════════════════════════════════════════════════════

if(CMAKE_PROJECT_NAME STREQUAL "PhosphorContextResolver" OR PHOSPHOR_ENGINE_LIBS_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# ═══════════════════════════════════════════════════════════════════════════════
# Install
# ═══════════════════════════════════════════════════════════════════════════════

if(NOT DEFINED KDE_INSTALL_LIBDIR)
    include(GNUInstallDirs)
    set(KDE_INSTALL_LIBDIR ${CMAKE_INSTALL_LIBDIR})
endif()
if(NOT DEFINED KDE_INSTALL_BINDIR)
    include(GNUInstallDirs)
    set(KDE_INSTALL_BINDIR ${CMAKE_INSTALL_BINDIR})
endif()

phosphor_install_targets(TARGETS PhosphorContextResolver EXPORT PhosphorContextResolverTargets)

phosphor_install_devel(EXPORT PhosphorContextResolverTargets
    FILE PhosphorContextResolverTargets.cmake
    NAMESPACE PhosphorContextResolver::
    DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/PhosphorContextResolver
)

include(CMakePackageConfigHelpers)
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/PhosphorContextResolverConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorContextResolverConfig.cmake"
    INSTALL_DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/PhosphorContextResolver
)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorContextResolverConfigVersion.cmake"
    VERSION ${PHOSPHORCONTEXTRESOLVER_VERSION}
    COMPATIBILITY SameMajorVersion
)
phosphor_install_devel(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorContextResolverConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorContextResolverConfigVersion.cmake"
    DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/PhosphorContextResolver
)

phosphor_install_devel(DIRECTORY include/PhosphorContext/
    DESTINATION ${KDE_INSTALL_INCLUDEDIR}/PhosphorContext
    FILES_MATCHING PATTERN "*.h"
)

phosphor_install_devel(FILES ${CMAKE_CURRENT_BINARY_DIR}/phosphorcontextresolver_export.h
    DESTINATION ${KDE_INSTALL_INCLUDEDIR}/PhosphorContext
)
