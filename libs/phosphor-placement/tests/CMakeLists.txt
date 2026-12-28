# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later

# PhosphorPlacement unit tests and microbenchmarks. Headless.

find_package(Qt6 REQUIRED COMPONENTS Test)

if(NOT TARGET PhosphorRules::PhosphorRules)
    find_package(PhosphorRules CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorScreens::Runtime)
    find_package(PhosphorScreens CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorTileEngine::PhosphorTileEngine)
    find_package(PhosphorTileEngine CONFIG REQUIRED)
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

function(pp_add_test _name)
    add_executable(${_name} ${ARGN})
    set_target_properties(${_name} PROPERTIES AUTOMOC ON)
    target_compile_features(${_name} PRIVATE cxx_std_23)
    target_link_libraries(${_name}
        PRIVATE
            Qt6::Test
            Qt6::Core
            PhosphorPlacement::PhosphorPlacement
            PhosphorSnapEngine::PhosphorSnapEngine
            PhosphorZones::PhosphorZones
            PhosphorEngine::PhosphorEngine
            PhosphorRules::PhosphorRules
            PhosphorScreens::Runtime
    )
    add_test(NAME ${_name} COMMAND ${_name})
    phosphor_apply_test_isolation(${_name})
    set_tests_properties(${_name} PROPERTIES LABELS "phosphorplacement")
endfunction()

pp_add_test(test_windowtrackingservice_dod test_windowtrackingservice_dod.cpp)

pp_add_test(test_engine_float_reopen test_engine_float_reopen.cpp)
target_link_libraries(test_engine_float_reopen PRIVATE PhosphorTileEngine::PhosphorTileEngine PhosphorTiles::PhosphorTiles)
# It has a QGuiApplication. Without this it aborts where no display is, and uses the display of the user elsewhere.
phosphor_append_test_environment(test_engine_float_reopen "QT_QPA_PLATFORM=offscreen")

pp_add_test(test_phosphorplacement_benchmark test_phosphorplacement_benchmark.cpp)
set_property(TEST test_phosphorplacement_benchmark APPEND PROPERTY LABELS "benchmark")
