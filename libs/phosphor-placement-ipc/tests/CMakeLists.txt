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
                         PhosphorZones)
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

add_executable(test_placement_ipc_host test_placement_ipc_host.cpp)
target_link_libraries(test_placement_ipc_host
    PRIVATE
        PhosphorPlacementIpcHost::PhosphorPlacementIpcHost
        PhosphorEngineRules::PhosphorEngineRules
        PhosphorLayer::PhosphorLayer
        PhosphorPaths::PhosphorPaths
        PhosphorProtocol::PhosphorProtocol
        PhosphorRules::PhosphorRules
        PhosphorScreens::PhosphorScreens
        PhosphorWorkspaces::PhosphorWorkspaces
        PhosphorZones::PhosphorZones
        Qt6::Gui
        Qt6::Test
)
target_compile_definitions(test_placement_ipc_host
    PRIVATE "PHOSPHOR_ENGINE_DATA_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../../../data\"")
set_target_properties(test_placement_ipc_host PROPERTIES AUTOMOC ON)
add_test(NAME PhosphorPlacementIpc::Host COMMAND test_placement_ipc_host)
phosphor_apply_test_isolation(test_placement_ipc_host PhosphorPlacementIpc::Host)
phosphor_append_test_environment(PhosphorPlacementIpc::Host "QT_QPA_PLATFORM=offscreen")
set_property(TEST PhosphorPlacementIpc::Host APPEND PROPERTY LABELS "phosphorplacementipc")
