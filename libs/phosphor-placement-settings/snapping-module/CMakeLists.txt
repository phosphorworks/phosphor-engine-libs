# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# The `placement-snapping` control module: a standalone plugin of the `control`
# seam that a phosphor-control ModuleHost loads. Its QML pages build directly
# on Phosphor.Design, Phosphor.Settings and Phosphor.Style with no Kirigami
# dependency, and share the placement session and config state with
# `placement.so` through PhosphorPlacementControlCore.

include("${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorSuite.cmake")

find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Core Gui Qml Quick)

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set_property(DIRECTORY APPEND PROPERTY COMPILE_OPTIONS "-Wno-missing-include-dirs")

set(phosphorplacementsnapping_SRCS
    snappingcomposition.cpp
    snappingcomposition.h
    snappinggeneralcontroller.cpp
    snappinggeneralcontroller.h
    snappinglayoutscontroller.cpp
    snappinglayoutscontroller.h
    snappingmodulelogging.h
    snappingsearchprovider.cpp
    snappingsearchprovider.h
    snappingvaluesource.cpp
    snappingvaluesource.h
)

add_library(PhosphorPlacementSnapping STATIC ${phosphorplacementsnapping_SRCS})

target_include_directories(PhosphorPlacementSnapping PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(PhosphorPlacementSnapping PUBLIC cxx_std_23)

target_link_libraries(PhosphorPlacementSnapping
    PUBLIC
        Qt6::Core
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
        PhosphorConfig::PhosphorConfig
        PhosphorControl::PhosphorControl
        PhosphorEngineRuntime::PhosphorEngineRuntime
        PhosphorIpc::PhosphorIpcCore
        PhosphorLayoutApi::PhosphorLayoutApi
        PhosphorPlacementControlCore::PhosphorPlacementControlCore
        PhosphorPlacementIpc::PhosphorPlacementIpc
        PhosphorRules::PhosphorRules
        PhosphorScreens::PhosphorScreens
        PhosphorZones::PhosphorZones
)

set(phosphorplacementsnapping_QML
    qml/SnappingGeneralPage.qml
    qml/SnappingLayoutsPage.qml
    qml/SnappingTriggerEditor.qml
)

qt_add_qml_module(PhosphorPlacementSnapping
    URI org.phosphor.placement.snapping
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml/org/phosphor/placement/snapping
    QML_FILES ${phosphorplacementsnapping_QML}
)

add_library(PhosphorPlacementSnappingModule MODULE
    snappingsettingsmodule.cpp
    snappingsettingsmodule.h
)

target_link_libraries(PhosphorPlacementSnappingModule
    PRIVATE
        PhosphorPlacementSnapping
        PhosphorPlacementSnappingplugin
        PhosphorPlacementControlCore::PhosphorPlacementControlCore
        PhosphorControl::PhosphorControl
        Qt6::Core
        Qt6::Gui
)

set_target_properties(PhosphorPlacementSnappingModule PROPERTIES
    PREFIX ""
    OUTPUT_NAME placement-snapping
    AUTOMOC ON
)

set(_snapping_module_metadata_flags "")
if(PHOSPHOR_PLACEMENT_SNAPPING_MODULE_TS_UNFINISHED)
    set(_snapping_module_metadata_flags UNFINISHED)
endif()
phosphor_add_control_module_metadata(PhosphorPlacementSnappingModule
    METADATA ${CMAKE_CURRENT_SOURCE_DIR}/placement-snapping-module.json
    VERSION ${PROJECT_VERSION}
    TS_FILES ${PHOSPHOR_PLACEMENT_SNAPPING_MODULE_TS_FILES}
    ${_snapping_module_metadata_flags})

phosphor_install_seam_plugin(PhosphorPlacementSnappingModule SEAM control)
