# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later

find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Test)

if(NOT TARGET PhosphorIpc::PhosphorIpcCore)
    find_package(PhosphorIpc CONFIG REQUIRED)
endif()
foreach(_pkg IN ITEMS PhosphorLayer PhosphorLayoutApi PhosphorPaths PhosphorProtocol PhosphorRules PhosphorScreens PhosphorShortcuts)
    if(NOT TARGET ${_pkg}::${_pkg})
        find_package(${_pkg} CONFIG REQUIRED)
    endif()
endforeach()

include("${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorSuite.cmake")
include("${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake")

set(PHOSPHOR_MODE_FIXTURE_DIR "${CMAKE_CURRENT_BINARY_DIR}/fixtures")

# Valid out-of-tree 4th placement mode fixture plugin.
add_library(fixture_monocle_mode MODULE
    fixtures/monocle_fixture_plugin.h
    fixtures/monocle_fixture_plugin.cpp
)
target_link_libraries(fixture_monocle_mode
    PRIVATE
        PhosphorEngine::PhosphorEngine
        PhosphorLayoutApi::PhosphorLayoutApi
        PhosphorRules::PhosphorRules
        Qt6::Core
)
set_target_properties(fixture_monocle_mode PROPERTIES
    PREFIX ""
    OUTPUT_NAME "fixture_monocle_mode"
    LIBRARY_OUTPUT_DIRECTORY "${PHOSPHOR_MODE_FIXTURE_DIR}"
    AUTOMOC ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)
set_source_files_properties(fixtures/monocle_fixture_plugin.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
phosphor_stamp_seam_plugin(fixture_monocle_mode)

# ABI-mismatched fixture plugin that aborts if dlopen maps it.
add_library(fixture_bad_abi_mode MODULE
    fixtures/bad_abi_fixture_plugin.h
    fixtures/bad_abi_fixture_plugin.cpp
)
target_link_libraries(fixture_bad_abi_mode
    PRIVATE
        PhosphorEngine::PhosphorEngine
        Qt6::Core
)
set_target_properties(fixture_bad_abi_mode PROPERTIES
    PREFIX ""
    OUTPUT_NAME "fixture_bad_abi_mode"
    LIBRARY_OUTPUT_DIRECTORY "${PHOSPHOR_MODE_FIXTURE_DIR}"
    AUTOMOC ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)
set(_bad_abi_entry "PhosphorEngineLibs 99.0+0000000000000000")
set_property(TARGET fixture_bad_abi_mode APPEND PROPERTY AUTOMOC_MOC_OPTIONS "-MAbi=${_bad_abi_entry}")
set(_bad_abi_stamp "${CMAKE_CURRENT_BINARY_DIR}/fixture_bad_abi_mode_stamp.txt")
_phosphor_write_abi_stamp_file(fixture_bad_abi_mode "${_bad_abi_stamp}" "${_bad_abi_entry}\n")
set_source_files_properties(fixtures/bad_abi_fixture_plugin.cpp PROPERTIES
    OBJECT_DEPENDS "${_bad_abi_stamp}"
    SKIP_UNITY_BUILD_INCLUSION ON
)

# Capability-gated fixture plugin requiring "experimental-cap".
add_library(fixture_capability_mode MODULE
    fixtures/capability_fixture_plugin.h
    fixtures/capability_fixture_plugin.cpp
)
target_link_libraries(fixture_capability_mode
    PRIVATE
        PhosphorEngine::PhosphorEngine
        Qt6::Core
)
set_target_properties(fixture_capability_mode PROPERTIES
    PREFIX ""
    OUTPUT_NAME "fixture_capability_mode"
    LIBRARY_OUTPUT_DIRECTORY "${PHOSPHOR_MODE_FIXTURE_DIR}"
    AUTOMOC ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)
set_source_files_properties(fixtures/capability_fixture_plugin.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
phosphor_stamp_seam_plugin(fixture_capability_mode)

add_executable(test_dynamic_placement_modes
    test_dynamic_placement_modes.cpp
)
target_link_libraries(test_dynamic_placement_modes
    PRIVATE
        PhosphorPlacementIpcHost::PhosphorPlacementIpcHost
        PhosphorPlacementIpc::PhosphorPlacementIpc
        PhosphorEngine::PhosphorEngine
        PhosphorEngineRuntime::PhosphorEngineRuntime
        PhosphorEngineRules::PhosphorEngineRules
        PhosphorIpc::PhosphorIpcCore
        PhosphorLayer::PhosphorLayer
        PhosphorLayoutApi::PhosphorLayoutApi
        PhosphorPaths::PhosphorPaths
        PhosphorProtocol::PhosphorProtocol
        PhosphorRules::PhosphorRules
        PhosphorScreens::PhosphorScreens
        PhosphorShortcuts::PhosphorShortcuts
        PhosphorWorkspaces::PhosphorWorkspaces
        PhosphorZones::PhosphorZones
        Qt6::Gui
        Qt6::Test
        ${CMAKE_DL_LIBS}
)
target_compile_definitions(test_dynamic_placement_modes
    PRIVATE
        "PHOSPHOR_CORE_MODE_PLUGIN_DIR=\"${PHOSPHOR_PLACEMENT_ENGINE_PLUGIN_OUTPUT_DIR}\""
        "PHOSPHOR_FIXTURE_MODE_PLUGIN_DIR=\"${PHOSPHOR_MODE_FIXTURE_DIR}\""
        "PHOSPHOR_ENGINE_DATA_DIR=\"${PROJECT_SOURCE_DIR}/data\""
)
set_target_properties(test_dynamic_placement_modes PROPERTIES AUTOMOC ON)
add_dependencies(test_dynamic_placement_modes
    PhosphorSnapModePlugin
    PhosphorAutotileModePlugin
    PhosphorScrollModePlugin
    fixture_monocle_mode
    fixture_bad_abi_mode
    fixture_capability_mode
)
add_test(NAME PhosphorEngine::DynamicPlacementModes COMMAND test_dynamic_placement_modes)
phosphor_apply_test_isolation(test_dynamic_placement_modes PhosphorEngine::DynamicPlacementModes)
phosphor_append_test_environment(PhosphorEngine::DynamicPlacementModes "QT_QPA_PLATFORM=offscreen")
set_property(TEST PhosphorEngine::DynamicPlacementModes APPEND PROPERTY LABELS "phosphorengine;phosphorplacementipc")
