# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# PhosphorPlacementIpc: the functions of the placement engine on a phosphor-ipc
# socket. The target PhosphorPlacementIpc has the names and the data types, for
# a client and for the host. It links no engine and no Qt GUI. The target
# PhosphorPlacementIpcBridge has the transport of a compositor whose engine is in
# another process, and PhosphorPlacementIpcHost has the functions, for a program
# that runs the engine. Each one has a CMake package of its own, so a client does
# not need what the others link.

cmake_minimum_required(VERSION 3.20)

set(PHOSPHORPLACEMENTIPC_VERSION "0.1.0")

if(DEFINED QT_MIN_VERSION)
    set(PHOSPHORPLACEMENTIPC_QT_MIN ${QT_MIN_VERSION})
else()
    set(PHOSPHORPLACEMENTIPC_QT_MIN "6.11.0")
endif()

if(NOT PROJECT_VERSION)
    project(PhosphorPlacementIpc VERSION ${PHOSPHORPLACEMENTIPC_VERSION} LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 23)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()

include(GenerateExportHeader)

if(PHOSPHOR_ENGINE_LIBS_CLIENT_ONLY)
    find_package(Qt6 ${PHOSPHORPLACEMENTIPC_QT_MIN} REQUIRED COMPONENTS Core)
    if(NOT TARGET PhosphorIpc::PhosphorIpcCore)
        find_package(PhosphorIpc CONFIG REQUIRED COMPONENTS Core)
    endif()
else()
    find_package(Qt6 ${PHOSPHORPLACEMENTIPC_QT_MIN} REQUIRED COMPONENTS Core DBus Gui)
    find_package(Wayland REQUIRED COMPONENTS Client)

    if(NOT TARGET PhosphorIpc::PhosphorIpcCore)
        find_package(PhosphorIpc CONFIG REQUIRED)
    endif()
    if(NOT TARGET PhosphorCompositor::PhosphorCompositor)
        find_package(PhosphorCompositor CONFIG REQUIRED)
    endif()
    if(NOT TARGET PhosphorProtocol::PhosphorProtocol)
        find_package(PhosphorProtocol CONFIG REQUIRED)
    endif()
    if(NOT TARGET PhosphorEngineRuntime::PhosphorEngineRuntime)
        find_package(PhosphorEngineRuntime CONFIG REQUIRED)
    endif()
    if(NOT TARGET PhosphorIdentity::PhosphorIdentity)
        find_package(PhosphorIdentity CONFIG REQUIRED)
    endif()
    if(NOT TARGET PhosphorLayoutApi::PhosphorLayoutApi)
        find_package(PhosphorLayoutApi CONFIG REQUIRED)
    endif()
    if(NOT TARGET PhosphorContextResolver::PhosphorContextResolver)
        find_package(PhosphorContextResolver CONFIG REQUIRED)
    endif()
    if(NOT TARGET PhosphorRules::PhosphorRules)
        find_package(PhosphorRules CONFIG REQUIRED)
    endif()
    if(NOT TARGET PhosphorScrollEngine::PhosphorScrollEngine)
        find_package(PhosphorScrollEngine CONFIG REQUIRED)
    endif()
    if(NOT TARGET PhosphorScreens::PhosphorScreens)
        find_package(PhosphorScreens CONFIG REQUIRED)
    endif()
    if(NOT TARGET PhosphorWorkspaces::PhosphorWorkspaces)
        find_package(PhosphorWorkspaces CONFIG REQUIRED)
    endif()
    if(NOT TARGET PhosphorZones::PhosphorZones)
        find_package(PhosphorZones CONFIG REQUIRED)
    endif()
    if(NOT TARGET PhosphorEngine::PhosphorEngine)
        find_package(PhosphorEngine CONFIG REQUIRED)
    endif()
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

add_library(PhosphorPlacementIpc SHARED
    include/PhosphorPlacementIpc/Names.h
    include/PhosphorPlacementIpc/PlacementTypes.h
    src/placementtypes.cpp
)
add_library(PhosphorPlacementIpc::PhosphorPlacementIpc ALIAS PhosphorPlacementIpc)

generate_export_header(PhosphorPlacementIpc
    EXPORT_FILE_NAME ${CMAKE_CURRENT_BINARY_DIR}/phosphorplacementipc_export.h
    EXPORT_MACRO_NAME PHOSPHORPLACEMENTIPC_EXPORT
)

target_include_directories(PhosphorPlacementIpc
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}>
        $<INSTALL_INTERFACE:${KDE_INSTALL_INCLUDEDIR}>
)

target_compile_features(PhosphorPlacementIpc PUBLIC cxx_std_23)

target_link_libraries(PhosphorPlacementIpc
    PUBLIC
        Qt6::Core
        PhosphorIpc::PhosphorIpcCore
)

set_target_properties(PhosphorPlacementIpc PROPERTIES
    VERSION ${PHOSPHORPLACEMENTIPC_VERSION}
    SOVERSION 0
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)

set(_placement_ipc_packages PhosphorPlacementIpc)
if(NOT PHOSPHOR_ENGINE_LIBS_CLIENT_ONLY)
    list(APPEND _placement_ipc_packages PhosphorPlacementIpcBridge PhosphorPlacementIpcHost)

    add_library(PhosphorPlacementIpcBridge SHARED
        include/PhosphorPlacementIpc/BridgeSignals.h
        include/PhosphorPlacementIpc/BridgeValues.h
        include/PhosphorPlacementIpc/IpcPlacementTransport.h
        src/bridge/bridgesignals.cpp
        src/bridge/bridgevalues.cpp
        src/bridge/ipcplacementtransport.cpp
    )
    add_library(PhosphorPlacementIpcBridge::PhosphorPlacementIpcBridge ALIAS PhosphorPlacementIpcBridge)

    generate_export_header(PhosphorPlacementIpcBridge
        EXPORT_FILE_NAME ${CMAKE_CURRENT_BINARY_DIR}/phosphorplacementipcbridge_export.h
        EXPORT_MACRO_NAME PHOSPHORPLACEMENTIPCBRIDGE_EXPORT
    )

    target_link_libraries(PhosphorPlacementIpcBridge
        PUBLIC
            PhosphorPlacementIpc::PhosphorPlacementIpc
            PhosphorCompositor::PhosphorCompositor
        PRIVATE
            Qt6::DBus
            PhosphorProtocol::PhosphorProtocol
    )

    set_target_properties(PhosphorPlacementIpcBridge PROPERTIES
        VERSION ${PHOSPHORPLACEMENTIPC_VERSION}
        SOVERSION 0
        AUTOMOC ON
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
    )

    add_library(PhosphorPlacementIpcHost SHARED
        include/PhosphorPlacementIpc/CompositorProcess.h
        include/PhosphorPlacementIpc/PlacementIpcHost.h
        src/bridge/bridgetarget.cpp
        src/bridge/bridgetarget.h
        src/bridge/compositorprocess.cpp
        src/bridge/parentpid.h
        src/placementipchost.cpp
        src/targets/assignmentchanges.cpp
        src/targets/assignmentchanges.h
        src/targets/assignmentstarget.cpp
        src/targets/assignmentstarget.h
        src/targets/daemontarget.cpp
        src/targets/daemontarget.h
        src/targets/desktopstarget.cpp
        src/targets/desktopstarget.h
        src/targets/enginetarget.cpp
        src/targets/enginetarget.h
        src/targets/layoutchange.cpp
        src/targets/layoutchange.h
        src/targets/layoutstarget.cpp
        src/targets/layoutstarget.h
        src/targets/modestarget.cpp
        src/targets/modestarget.h
        src/targets/overlaytarget.cpp
        src/targets/overlaytarget.h
        src/targets/placementreads.cpp
        src/targets/placementreads.h
        src/targets/placementtarget.cpp
        src/targets/placementtarget.h
        src/targets/placementwrites.cpp
        src/targets/placementwrites.h
        src/targets/rulechange.cpp
        src/targets/rulechange.h
        src/targets/rulestarget.cpp
        src/targets/rulestarget.h
        src/targets/screenstarget.cpp
        src/targets/screenstarget.h
        src/targets/settingstarget.cpp
        src/targets/settingstarget.h
        src/targets/striptarget.cpp
        src/targets/striptarget.h
    )
    add_library(PhosphorPlacementIpcHost::PhosphorPlacementIpcHost ALIAS PhosphorPlacementIpcHost)

    generate_export_header(PhosphorPlacementIpcHost
        EXPORT_FILE_NAME ${CMAKE_CURRENT_BINARY_DIR}/phosphorplacementipchost_export.h
        EXPORT_MACRO_NAME PHOSPHORPLACEMENTIPCHOST_EXPORT
    )

    # The target `assignments` has a method with the name `slots`, which Qt defines as a macro.
    target_compile_definitions(PhosphorPlacementIpcHost PRIVATE QT_NO_KEYWORDS)
    target_link_libraries(PhosphorPlacementIpcHost
        PUBLIC
            PhosphorPlacementIpc::PhosphorPlacementIpc
            PhosphorEngineRuntime::PhosphorEngineRuntime
        PRIVATE
            Qt6::DBus
            Qt6::Gui
            Wayland::Client
            PhosphorPlacementIpcBridge::PhosphorPlacementIpcBridge
            PhosphorProtocol::PhosphorProtocol
            PhosphorContextResolver::PhosphorContextResolver
            PhosphorEngine::PhosphorEngine
            PhosphorIdentity::PhosphorIdentity
            PhosphorLayoutApi::PhosphorLayoutApi
            PhosphorRules::PhosphorRules
            PhosphorScreens::PhosphorScreens
            PhosphorScrollEngine::PhosphorScrollEngine
            PhosphorWorkspaces::PhosphorWorkspaces
            PhosphorZones::PhosphorZones
    )

    set_target_properties(PhosphorPlacementIpcHost PROPERTIES
        VERSION ${PHOSPHORPLACEMENTIPC_VERSION}
        SOVERSION 0
        AUTOMOC ON
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
    )

    if(CMAKE_PROJECT_NAME STREQUAL "PhosphorPlacementIpc" OR PHOSPHOR_ENGINE_LIBS_TESTS)
        enable_testing()
        add_subdirectory(tests)
    endif()
endif()

include(CMakePackageConfigHelpers)
foreach(package IN ITEMS ${_placement_ipc_packages})
    phosphor_install_targets(TARGETS ${package} EXPORT ${package}Targets)
    phosphor_install_devel(EXPORT ${package}Targets
        FILE ${package}Targets.cmake
        NAMESPACE ${package}::
        DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/${package}
    )
    configure_package_config_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/${package}Config.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/${package}Config.cmake"
        INSTALL_DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/${package}
    )
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/${package}ConfigVersion.cmake"
        VERSION ${PHOSPHORPLACEMENTIPC_VERSION}
        COMPATIBILITY SameMajorVersion
    )
    phosphor_install_devel(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/${package}Config.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/${package}ConfigVersion.cmake"
        DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/${package}
    )
endforeach()

if(PHOSPHOR_ENGINE_LIBS_CLIENT_ONLY)
    phosphor_install_devel(FILES
        include/PhosphorPlacementIpc/Names.h
        include/PhosphorPlacementIpc/PlacementTypes.h
        ${CMAKE_CURRENT_BINARY_DIR}/phosphorplacementipc_export.h
        DESTINATION ${KDE_INSTALL_INCLUDEDIR}/PhosphorPlacementIpc
    )
else()
    phosphor_install_devel(DIRECTORY include/PhosphorPlacementIpc/
        DESTINATION ${KDE_INSTALL_INCLUDEDIR}/PhosphorPlacementIpc
        FILES_MATCHING PATTERN "*.h"
    )

    phosphor_install_devel(FILES
        ${CMAKE_CURRENT_BINARY_DIR}/phosphorplacementipc_export.h
        ${CMAKE_CURRENT_BINARY_DIR}/phosphorplacementipcbridge_export.h
        ${CMAKE_CURRENT_BINARY_DIR}/phosphorplacementipchost_export.h
        DESTINATION ${KDE_INSTALL_INCLUDEDIR}/PhosphorPlacementIpc
    )
endif()
