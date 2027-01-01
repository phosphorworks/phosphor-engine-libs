# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# The `placement-tiling` control module: a standalone plugin of the `control`
# seam that a phosphor-control ModuleHost loads. Its QML pages build directly
# on Phosphor.Design, Phosphor.Settings and Phosphor.Style with no Kirigami
# dependency, and share the placement session and config state with
# `placement.so` and `placement-snapping.so` through PhosphorPlacementControlCore.

include("${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorSuite.cmake")

find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Core Gui Qml Quick)

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set_property(DIRECTORY APPEND PROPERTY COMPILE_OPTIONS "-Wno-missing-include-dirs")

set(phosphorplacementtiling_SRCS
    tilingalgorithmscontroller.cpp
    tilingalgorithmscontroller.h
    tilingcomposition.cpp
    tilingcomposition.h
    tilinggeneralcontroller.cpp
    tilinggeneralcontroller.h
    tilingmodulelogging.h
    tilingsearchprovider.cpp
    tilingsearchprovider.h
    tilingvaluesource.cpp
    tilingvaluesource.h
)

add_library(PhosphorPlacementTiling STATIC ${phosphorplacementtiling_SRCS})

target_include_directories(PhosphorPlacementTiling PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(PhosphorPlacementTiling PUBLIC cxx_std_23)

target_link_libraries(PhosphorPlacementTiling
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
        PhosphorTiles::PhosphorTiles
        PhosphorZones::PhosphorZones
)

set(phosphorplacementtiling_QML
    qml/TilingGeneralPage.qml
    qml/TilingAlgorithmsPage.qml
)

qt_add_qml_module(PhosphorPlacementTiling
    URI org.phosphor.placement.tiling
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml/org/phosphor/placement/tiling
    QML_FILES ${phosphorplacementtiling_QML}
)

add_library(PhosphorPlacementTilingModule MODULE
    tilingsettingsmodule.cpp
    tilingsettingsmodule.h
)

target_link_libraries(PhosphorPlacementTilingModule
    PRIVATE
        PhosphorPlacementTiling
        PhosphorPlacementTilingplugin
        PhosphorPlacementControlCore::PhosphorPlacementControlCore
        PhosphorControl::PhosphorControl
        Qt6::Core
        Qt6::Gui
)

set_target_properties(PhosphorPlacementTilingModule PROPERTIES
    PREFIX ""
    OUTPUT_NAME placement-tiling
    AUTOMOC ON
)

set(_tiling_module_metadata_flags "")
if(PHOSPHOR_PLACEMENT_TILING_MODULE_TS_UNFINISHED)
    set(_tiling_module_metadata_flags UNFINISHED)
endif()
phosphor_add_control_module_metadata(PhosphorPlacementTilingModule
    METADATA ${CMAKE_CURRENT_SOURCE_DIR}/placement-tiling-module.json
    VERSION ${PROJECT_VERSION}
    TS_FILES ${PHOSPHOR_PLACEMENT_TILING_MODULE_TS_FILES}
    ${_tiling_module_metadata_flags})

phosphor_install_seam_plugin(PhosphorPlacementTilingModule SEAM control)
