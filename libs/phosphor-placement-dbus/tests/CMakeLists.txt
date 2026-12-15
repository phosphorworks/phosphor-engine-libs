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

if(NOT TARGET PhosphorLayer::PhosphorLayer)
    find_package(PhosphorLayer CONFIG REQUIRED)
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

add_executable(test_placement_dbus_dod test_placement_dbus_dod.cpp)
target_link_libraries(test_placement_dbus_dod
    PRIVATE
        PhosphorPlacementDBus::PhosphorPlacementDBus
        PhosphorLayer::PhosphorLayer
        PhosphorPaths::PhosphorPaths
        PhosphorRules::PhosphorRules
        PhosphorZones::PhosphorZones
        Qt6::Core
        Qt6::DBus
        Qt6::Gui
        Qt6::Test
)
set_target_properties(test_placement_dbus_dod PROPERTIES
    AUTOMOC ON
)
add_test(NAME PhosphorPlacementDBus::Dod COMMAND test_placement_dbus_dod)
phosphor_apply_test_isolation(test_placement_dbus_dod PhosphorPlacementDBus::Dod)
phosphor_append_test_environment(PhosphorPlacementDBus::Dod "QT_QPA_PLATFORM=offscreen")
set_property(TEST PhosphorPlacementDBus::Dod APPEND PROPERTY LABELS "phosphorplacementdbus")

add_executable(test_placement_dbus_benchmark test_placement_dbus_benchmark.cpp)
target_link_libraries(test_placement_dbus_benchmark
    PRIVATE
        PhosphorPlacementDBus::PhosphorPlacementDBus
        PhosphorLayer::PhosphorLayer
        PhosphorPaths::PhosphorPaths
        PhosphorRules::PhosphorRules
        PhosphorZones::PhosphorZones
        Qt6::Core
        Qt6::DBus
        Qt6::Gui
        Qt6::Test
)
set_target_properties(test_placement_dbus_benchmark PROPERTIES
    AUTOMOC ON
)
add_test(NAME PhosphorPlacementDBus::Benchmark COMMAND test_placement_dbus_benchmark)
phosphor_apply_test_isolation(test_placement_dbus_benchmark PhosphorPlacementDBus::Benchmark)
phosphor_append_test_environment(PhosphorPlacementDBus::Benchmark "QT_QPA_PLATFORM=offscreen")
set_property(TEST PhosphorPlacementDBus::Benchmark APPEND PROPERTY LABELS "phosphorplacementdbus" "benchmark")
