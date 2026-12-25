# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# PhosphorPlacementDBus — the org.phosphor_works.Placement D-Bus adaptors and
# host registration helper shared by external-bridge daemons and in-process
# compositors. Keeps the QDBusAbstractAdaptor server bindings out of
# PhosphorEngineRuntime.

cmake_minimum_required(VERSION 3.20)

set(PHOSPHORPLACEMENTDBUS_VERSION "0.1.0")

if(DEFINED QT_MIN_VERSION)
    set(PHOSPHORPLACEMENTDBUS_QT_MIN ${QT_MIN_VERSION})
else()
    set(PHOSPHORPLACEMENTDBUS_QT_MIN "6.11.0")
endif()

if(NOT PROJECT_VERSION)
    project(PhosphorPlacementDBus VERSION ${PHOSPHORPLACEMENTDBUS_VERSION} LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 23)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()

include(GenerateExportHeader)

find_package(Qt6 ${PHOSPHORPLACEMENTDBUS_QT_MIN} REQUIRED COMPONENTS Core DBus)
set(CMAKE_AUTOMOC ON)

if(NOT TARGET PhosphorEngineRuntime::PhosphorEngineRuntime)
    find_package(PhosphorEngineRuntime CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorPlacementIpcHost::PhosphorPlacementIpcHost)
    find_package(PhosphorPlacementIpcHost CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorProtocol::PhosphorProtocol)
    find_package(PhosphorProtocol CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorScreens::PhosphorScreens)
    find_package(PhosphorScreens CONFIG REQUIRED)
endif()

set(phosphorplacementdbus_public_HDRS
    include/PhosphorPlacementDBus/AutotileAdaptor.h
    include/PhosphorPlacementDBus/CompositorBridgeAdaptor.h
    include/PhosphorPlacementDBus/ControlAdaptor.h
    include/PhosphorPlacementDBus/DBusHelpers.h
    include/PhosphorPlacementDBus/DBusVariantUtils.h
    include/PhosphorPlacementDBus/LayoutAdaptor.h
    include/PhosphorPlacementDBus/OverlayAdaptor.h
    include/PhosphorPlacementDBus/PlacementDBusHost.h
    include/PhosphorPlacementDBus/RuleAdaptor.h
    include/PhosphorPlacementDBus/ScrollingAdaptor.h
    include/PhosphorPlacementDBus/SettingsAdaptor.h
    include/PhosphorPlacementDBus/ShaderAdaptor.h
    include/PhosphorPlacementDBus/SnapAdaptor.h
    include/PhosphorPlacementDBus/TilingAdaptor.h
    include/PhosphorPlacementDBus/WindowDragAdaptor.h
    include/PhosphorPlacementDBus/WindowTrackingAdaptor.h
    include/PhosphorPlacementDBus/ZoneDetectionAdaptor.h
)

set(phosphorplacementdbus_SRCS
    src/autotileadaptor.cpp
    src/compositorbridgeadaptor.cpp
    src/controladaptor.cpp
    src/dbushelpers.cpp
    src/dbusvariantutils.cpp
    src/layoutadaptor.cpp
    src/overlayadaptor.cpp
    src/placementdbushost.cpp
    src/ruleadaptor.cpp
    src/scrollingadaptor.cpp
    src/settingsadaptor.cpp
    src/shaderadaptor.cpp
    src/snapadaptor.cpp
    src/tilingadaptor.cpp
    src/windowdragadaptor.cpp
    src/windowtrackingadaptor.cpp
    src/zonedetectionadaptor.cpp
)

if(NOT COMMAND phosphor_install_targets)
    find_package(PhosphorPaths REQUIRED)
endif()

add_library(PhosphorPlacementDBus SHARED
    ${phosphorplacementdbus_public_HDRS}
    ${phosphorplacementdbus_SRCS}
)

add_library(PhosphorPlacementDBus::PhosphorPlacementDBus ALIAS PhosphorPlacementDBus)

generate_export_header(PhosphorPlacementDBus
    EXPORT_FILE_NAME ${CMAKE_CURRENT_BINARY_DIR}/phosphorplacementdbus_export.h
    EXPORT_MACRO_NAME PHOSPHORPLACEMENTDBUS_EXPORT
)

if(NOT DEFINED KDE_INSTALL_INCLUDEDIR)
    include(GNUInstallDirs)
    set(KDE_INSTALL_INCLUDEDIR ${CMAKE_INSTALL_INCLUDEDIR})
endif()

target_include_directories(PhosphorPlacementDBus
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}>
        $<INSTALL_INTERFACE:${KDE_INSTALL_INCLUDEDIR}>
)

target_compile_features(PhosphorPlacementDBus PUBLIC cxx_std_23)

target_link_libraries(PhosphorPlacementDBus
    PUBLIC
        Qt6::Core
        Qt6::DBus
        PhosphorEngineRuntime::PhosphorEngineRuntime
        PhosphorPlacementIpcHost::PhosphorPlacementIpcHost
        PhosphorProtocol::PhosphorProtocol
        PhosphorScreens::PhosphorScreens
)

set_target_properties(PhosphorPlacementDBus PROPERTIES
    VERSION ${PHOSPHORPLACEMENTDBUS_VERSION}
    SOVERSION 0
    AUTOMOC ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)

if(CMAKE_PROJECT_NAME STREQUAL "PhosphorPlacementDBus" OR PHOSPHOR_ENGINE_LIBS_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(NOT DEFINED KDE_INSTALL_LIBDIR)
    include(GNUInstallDirs)
    set(KDE_INSTALL_LIBDIR ${CMAKE_INSTALL_LIBDIR})
endif()
if(NOT DEFINED KDE_INSTALL_BINDIR)
    include(GNUInstallDirs)
    set(KDE_INSTALL_BINDIR ${CMAKE_INSTALL_BINDIR})
endif()

phosphor_install_targets(TARGETS PhosphorPlacementDBus EXPORT PhosphorPlacementDBusTargets)

phosphor_install_devel(EXPORT PhosphorPlacementDBusTargets
    FILE PhosphorPlacementDBusTargets.cmake
    NAMESPACE PhosphorPlacementDBus::
    DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/PhosphorPlacementDBus
)

include(CMakePackageConfigHelpers)
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/PhosphorPlacementDBusConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorPlacementDBusConfig.cmake"
    INSTALL_DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/PhosphorPlacementDBus
)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorPlacementDBusConfigVersion.cmake"
    VERSION ${PHOSPHORPLACEMENTDBUS_VERSION}
    COMPATIBILITY SameMajorVersion
)
phosphor_install_devel(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorPlacementDBusConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorPlacementDBusConfigVersion.cmake"
    DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/PhosphorPlacementDBus
)

phosphor_install_devel(DIRECTORY include/PhosphorPlacementDBus/
    DESTINATION ${KDE_INSTALL_INCLUDEDIR}/PhosphorPlacementDBus
    FILES_MATCHING PATTERN "*.h"
)

phosphor_install_devel(FILES ${CMAKE_CURRENT_BINARY_DIR}/phosphorplacementdbus_export.h
    DESTINATION ${KDE_INSTALL_INCLUDEDIR}/PhosphorPlacementDBus
)
