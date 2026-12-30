# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# PhosphorPlacementControlCore — shared session and host resolution library for
# placement control modules (`placement.so` and per-mode `placement-<mode>.so`).
#
# Built standalone or as a subdirectory of phosphor-engine-libs. Must not depend
# on any host app (guarded by phosphor_placement_module_firewall).

cmake_minimum_required(VERSION 3.20)

set(PHOSPHORPLACEMENTCONTROLCORE_VERSION "0.1.0")

if(DEFINED QT_MIN_VERSION)
    set(PHOSPHORPLACEMENTCONTROLCORE_QT_MIN ${QT_MIN_VERSION})
else()
    set(PHOSPHORPLACEMENTCONTROLCORE_QT_MIN "6.11.0")
endif()

if(NOT PROJECT_VERSION)
    project(PhosphorPlacementControlCore VERSION ${PHOSPHORPLACEMENTCONTROLCORE_VERSION} LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 23)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()

include(GenerateExportHeader)

find_package(Qt6 ${PHOSPHORPLACEMENTCONTROLCORE_QT_MIN} REQUIRED COMPONENTS Core)

if(NOT TARGET PhosphorConfig::PhosphorConfig)
    find_package(PhosphorConfig CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorControl::PhosphorControl)
    find_package(PhosphorControl CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorEngine::PhosphorEngine)
    find_package(PhosphorEngine CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorEngineRuntime::PhosphorEngineRuntime)
    find_package(PhosphorEngineRuntime CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorIpc::PhosphorIpcCore)
    find_package(PhosphorIpc CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorPlacementIpc::PhosphorPlacementIpc)
    find_package(PhosphorPlacementIpc CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorProtocol::Types)
    find_package(PhosphorProtocol CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorRegistry::PhosphorRegistry)
    find_package(PhosphorRegistry CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorRules::PhosphorRules)
    find_package(PhosphorRules CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorTiles::PhosphorTiles)
    find_package(PhosphorTiles CONFIG REQUIRED)
endif()
if(NOT COMMAND phosphor_install_targets)
    find_package(PhosphorPaths REQUIRED)
endif()

if(NOT DEFINED KDE_INSTALL_INCLUDEDIR)
    include(GNUInstallDirs)
    set(KDE_INSTALL_INCLUDEDIR ${CMAKE_INSTALL_INCLUDEDIR})
endif()
if(NOT DEFINED KDE_INSTALL_LIBDIR)
    include(GNUInstallDirs)
    set(KDE_INSTALL_LIBDIR ${CMAKE_INSTALL_LIBDIR})
endif()

add_library(PhosphorPlacementControlCore SHARED
    include/PhosphorPlacementControlCore/AlgorithmScaffold.h
    include/PhosphorPlacementControlCore/ISettingsSession.h
    include/PhosphorPlacementControlCore/PlacementControlSession.h
    include/PhosphorPlacementControlCore/PlacementHostResolver.h
    include/PhosphorPlacementControlCore/PlacementIpcClient.h
    include/PhosphorPlacementControlCore/PlacementModeMismatch.h
    include/PhosphorPlacementControlCore/PlacementServiceWatcher.h
    src/algorithmscaffold.cpp
    src/placementcontrolsession.cpp
    src/placementhostresolver.cpp
    src/placementipcclient.cpp
    src/placementmodemismatch.cpp
    src/placementservicewatcher.cpp
)
add_library(PhosphorPlacementControlCore::PhosphorPlacementControlCore ALIAS PhosphorPlacementControlCore)

generate_export_header(PhosphorPlacementControlCore
    EXPORT_FILE_NAME ${CMAKE_CURRENT_BINARY_DIR}/phosphorplacementcontrolcore_export.h
    EXPORT_MACRO_NAME PHOSPHORPLACEMENTCONTROLCORE_EXPORT
)

target_include_directories(PhosphorPlacementControlCore
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}>
        $<INSTALL_INTERFACE:${KDE_INSTALL_INCLUDEDIR}>
)

target_compile_features(PhosphorPlacementControlCore PUBLIC cxx_std_23)

target_link_libraries(PhosphorPlacementControlCore
    PUBLIC
        Qt6::Core
        PhosphorConfig::PhosphorConfig
        PhosphorControl::PhosphorControl
        PhosphorEngineRuntime::PhosphorEngineRuntime
        PhosphorIpc::PhosphorIpcCore
        PhosphorPlacementIpc::PhosphorPlacementIpc
        PhosphorRegistry::PhosphorRegistry
        PhosphorRules::PhosphorRules
    PRIVATE
        PhosphorEngine::PhosphorEngine
        PhosphorProtocol::Types
        PhosphorTiles::PhosphorTiles
)

set_target_properties(PhosphorPlacementControlCore PROPERTIES
    VERSION ${PHOSPHORPLACEMENTCONTROLCORE_VERSION}
    SOVERSION 0
    AUTOMOC ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)

if(CMAKE_PROJECT_NAME STREQUAL "PhosphorPlacementControlCore" OR PHOSPHOR_ENGINE_LIBS_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

include(CMakePackageConfigHelpers)
phosphor_install_targets(TARGETS PhosphorPlacementControlCore EXPORT PhosphorPlacementControlCoreTargets)
phosphor_install_devel(EXPORT PhosphorPlacementControlCoreTargets
    FILE PhosphorPlacementControlCoreTargets.cmake
    NAMESPACE PhosphorPlacementControlCore::
    DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/PhosphorPlacementControlCore
)
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/PhosphorPlacementControlCoreConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorPlacementControlCoreConfig.cmake"
    INSTALL_DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/PhosphorPlacementControlCore
)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorPlacementControlCoreConfigVersion.cmake"
    VERSION ${PHOSPHORPLACEMENTCONTROLCORE_VERSION}
    COMPATIBILITY SameMajorVersion
)
phosphor_install_devel(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorPlacementControlCoreConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorPlacementControlCoreConfigVersion.cmake"
    DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/PhosphorPlacementControlCore
)
phosphor_install_devel(DIRECTORY include/PhosphorPlacementControlCore/
    DESTINATION ${KDE_INSTALL_INCLUDEDIR}/PhosphorPlacementControlCore
    FILES_MATCHING PATTERN "*.h"
)
phosphor_install_devel(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/phosphorplacementcontrolcore_export.h
    DESTINATION ${KDE_INSTALL_INCLUDEDIR}/PhosphorPlacementControlCore
)
