# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later

find_package(Qt6 ${PHOSPHORPLACEMENTCONTROLCORE_QT_MIN} REQUIRED COMPONENTS Test)

if(NOT TARGET PhosphorPaths::PhosphorPaths)
    find_package(PhosphorPaths CONFIG REQUIRED)
endif()

if(PHOSPHOR_LIBS_CMAKE_DIR AND EXISTS "${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake")
    include(${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake)
else()
    function(phosphor_apply_test_isolation _target)
    endfunction()
    function(phosphor_append_test_environment _test_name)
        set_property(TEST ${_test_name} APPEND PROPERTY ENVIRONMENT ${ARGN})
    endfunction()
endif()

add_executable(test_placement_control_core test_placement_control_core.cpp)
set_target_properties(test_placement_control_core PROPERTIES AUTOMOC ON)
target_link_libraries(test_placement_control_core
    PRIVATE
        PhosphorPlacementControlCore::PhosphorPlacementControlCore
        PhosphorConfig::PhosphorConfig
        PhosphorControl::PhosphorControl
        PhosphorEngineRuntime::PhosphorEngineRuntime
        PhosphorIpc::PhosphorIpcCore
        PhosphorPaths::PhosphorPaths
        PhosphorRules::PhosphorRules
        Qt6::Core
        Qt6::Test
)
add_test(NAME test_placement_control_core COMMAND test_placement_control_core)
phosphor_apply_test_isolation(test_placement_control_core)
phosphor_append_test_environment(test_placement_control_core "QT_QPA_PLATFORM=offscreen")
set_property(TEST test_placement_control_core APPEND PROPERTY LABELS "phosphorplacementcontrolcore")
