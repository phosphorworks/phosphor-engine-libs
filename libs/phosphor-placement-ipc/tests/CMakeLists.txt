# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later

find_package(Qt6 ${PHOSPHORPLACEMENTIPC_QT_MIN} REQUIRED COMPONENTS Test)

if(PHOSPHOR_LIBS_CMAKE_DIR AND EXISTS "${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake")
    include(${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake)
else()
    function(phosphor_apply_test_isolation _target)
    endfunction()
    function(phosphor_append_test_environment _test_name)
        set_property(TEST ${_test_name} APPEND PROPERTY ENVIRONMENT ${ARGN})
    endfunction()
endif()

foreach(package IN ITEMS PhosphorEngineRules PhosphorLayer PhosphorPaths PhosphorProtocol PhosphorRules
                         PhosphorTileEngine PhosphorZones)
    if(NOT TARGET ${package}::${package})
        find_package(${package} CONFIG REQUIRED)
    endif()
endforeach()

add_executable(test_placement_ipc_types test_placement_ipc_types.cpp)
target_link_libraries(test_placement_ipc_types
    PRIVATE
        PhosphorPlacementIpc::PhosphorPlacementIpc
        Qt6::Test
)
set_target_properties(test_placement_ipc_types PROPERTIES AUTOMOC ON)
add_test(NAME PhosphorPlacementIpc::Types COMMAND test_placement_ipc_types)
phosphor_apply_test_isolation(test_placement_ipc_types PhosphorPlacementIpc::Types)
set_property(TEST PhosphorPlacementIpc::Types APPEND PROPERTY LABELS "phosphorplacementipc")

# Each one has an engine without a display.
foreach(name IN ITEMS Host Writes Edits Layouts Settings)
    string(TOLOWER ${name} suffix)
    set(test test_placement_ipc_${suffix})
    add_executable(${test} ${test}.cpp placementipcfixture.h)
    target_link_libraries(${test}
        PRIVATE
            PhosphorPlacementIpcHost::PhosphorPlacementIpcHost
            PhosphorEngineRules::PhosphorEngineRules
            PhosphorLayer::PhosphorLayer
            PhosphorPaths::PhosphorPaths
            PhosphorProtocol::PhosphorProtocol
            PhosphorRules::PhosphorRules
            PhosphorScreens::PhosphorScreens
            PhosphorTileEngine::PhosphorTileEngine
            PhosphorWorkspaces::PhosphorWorkspaces
            PhosphorZones::PhosphorZones
            Qt6::Gui
            Qt6::Test
    )
    target_compile_definitions(${test}
        PRIVATE "PHOSPHOR_ENGINE_DATA_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../../../data\"")
    set_target_properties(${test} PROPERTIES AUTOMOC ON)
    add_test(NAME PhosphorPlacementIpc::${name} COMMAND ${test})
    phosphor_apply_test_isolation(${test} PhosphorPlacementIpc::${name})
    phosphor_append_test_environment(PhosphorPlacementIpc::${name} "QT_QPA_PLATFORM=offscreen")
    set_property(TEST PhosphorPlacementIpc::${name} APPEND PROPERTY LABELS "phosphorplacementipc")
endforeach()
