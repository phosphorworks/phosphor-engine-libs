# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later

find_package(Qt6 ${PHOSPHORPLACEMENTDBUS_QT_MIN} REQUIRED COMPONENTS Test DBus)

if(PHOSPHOR_LIBS_CMAKE_DIR AND EXISTS "${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake")
    include(${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake)
else()
    function(phosphor_apply_test_isolation _target)
    endfunction()
    function(phosphor_append_test_environment _test_name)
        set_property(TEST ${_test_name} APPEND PROPERTY ENVIRONMENT ${ARGN})
    endfunction()
endif()

if(NOT TARGET PhosphorPaths::PhosphorPaths)
    find_package(PhosphorPaths CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorRules::PhosphorRules)
    find_package(PhosphorRules CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorZones::PhosphorZones)
    find_package(PhosphorZones CONFIG REQUIRED)
endif()

add_executable(test_placement_dbus test_placement_dbus.cpp)
target_link_libraries(test_placement_dbus
    PRIVATE
        PhosphorPlacementDBus::PhosphorPlacementDBus
        PhosphorPaths::PhosphorPaths
        PhosphorRules::PhosphorRules
        PhosphorZones::PhosphorZones
        Qt6::Core
        Qt6::DBus
        Qt6::Test
)
set_target_properties(test_placement_dbus PROPERTIES
    AUTOMOC ON
)
add_test(NAME PhosphorPlacementDBus::PlacementDBus COMMAND test_placement_dbus)
phosphor_apply_test_isolation(test_placement_dbus PhosphorPlacementDBus::PlacementDBus)
set_property(TEST PhosphorPlacementDBus::PlacementDBus APPEND PROPERTY LABELS "phosphorplacementdbus")
