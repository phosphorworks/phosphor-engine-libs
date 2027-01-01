# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# The `placement-scrolling` control module: a standalone plugin of the `control`
# seam that a phosphor-control ModuleHost loads. Its QML pages build directly
# on Phosphor.Design, Phosphor.Settings and Phosphor.Style with no Kirigami
# dependency, and share the placement session and config state with sibling
# placement modules through PhosphorPlacementControlCore.

include("${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorSuite.cmake")

find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Core Gui Qml Quick)

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set_property(DIRECTORY APPEND PROPERTY COMPILE_OPTIONS "-Wno-missing-include-dirs")

set(phosphorplacementscrolling_SRCS
    scrollingcolumnscontroller.cpp
    scrollingcolumnscontroller.h
    scrollingcomposition.cpp
    scrollingcomposition.h
    scrollinggeneralcontroller.cpp
    scrollinggeneralcontroller.h
    scrollingmodulelogging.h
    scrollingsearchprovider.cpp
    scrollingsearchprovider.h
    scrollingsettingsmodule.h
    scrollingtabscontroller.cpp
    scrollingtabscontroller.h
    scrollingtemplatescontroller.cpp
    scrollingtemplatescontroller.h
    scrollingvaluesource.cpp
    scrollingvaluesource.h
)

# Keep the plugin entry point only in the MODULE target so moc does not compile
# Q_PLUGIN_METADATA twice.
list(REMOVE_ITEM phosphorplacementscrolling_SRCS scrollingsettingsmodule.h)

add_library(PhosphorPlacementScrolling STATIC ${phosphorplacementscrolling_SRCS})

target_include_directories(PhosphorPlacementScrolling PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(PhosphorPlacementScrolling PUBLIC cxx_std_23)

target_link_libraries(PhosphorPlacementScrolling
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

set(phosphorplacementscrolling_QML
    qml/ScrollingColumnsPage.qml
    qml/ScrollingGeneralPage.qml
    qml/ScrollingPresetListEditor.qml
    qml/ScrollingTabsPage.qml
    qml/ScrollingTemplatesPage.qml
    qml/ScrollingTriggerEditor.qml
)

qt_add_qml_module(PhosphorPlacementScrolling
    URI Phosphor.Placement.Scrolling
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml/Phosphor/Placement/Scrolling
    QML_FILES ${phosphorplacementscrolling_QML}
)

add_library(PhosphorPlacementScrollingModule MODULE
    scrollingsettingsmodule.cpp
    scrollingsettingsmodule.h
)

target_link_libraries(PhosphorPlacementScrollingModule
    PRIVATE
        PhosphorPlacementScrolling
        PhosphorPlacementScrollingplugin
        PhosphorPlacementControlCore::PhosphorPlacementControlCore
        PhosphorControl::PhosphorControl
        Qt6::Core
        Qt6::Gui
)

set_target_properties(PhosphorPlacementScrollingModule PROPERTIES
    PREFIX ""
    OUTPUT_NAME placement-scrolling
    AUTOMOC ON
)

set(_scrolling_module_metadata_flags "")
if(PHOSPHOR_PLACEMENT_SCROLLING_MODULE_TS_UNFINISHED)
    set(_scrolling_module_metadata_flags UNFINISHED)
endif()
phosphor_add_control_module_metadata(PhosphorPlacementScrollingModule
    METADATA ${CMAKE_CURRENT_SOURCE_DIR}/placement-scrolling-module.json
    VERSION ${PROJECT_VERSION}
    TS_FILES ${PHOSPHOR_PLACEMENT_SCROLLING_MODULE_TS_FILES}
    ${_scrolling_module_metadata_flags})

phosphor_install_seam_plugin(PhosphorPlacementScrollingModule SEAM control)
