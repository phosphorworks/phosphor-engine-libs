# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later

# PhosphorTileEngine unit tests and microbenchmarks. Headless.

find_package(Qt6 REQUIRED COMPONENTS Test)

if(PHOSPHOR_LIBS_CMAKE_DIR AND EXISTS "${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake")
    include(${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake)
else()
    function(phosphor_apply_test_isolation _target)
    endfunction()
    function(phosphor_append_test_environment _test_name)
        set_property(TEST ${_test_name} APPEND PROPERTY ENVIRONMENT ${ARGN})
    endfunction()
endif()

function(pte_add_test _name)
    add_executable(${_name} ${ARGN})
    set_target_properties(${_name} PROPERTIES AUTOMOC ON)
    target_compile_features(${_name} PRIVATE cxx_std_23)
    target_link_libraries(${_name}
        PRIVATE
            Qt6::Test
            Qt6::Core
            PhosphorTileEngine::PhosphorTileEngine
            PhosphorTiles::PhosphorTiles
            PhosphorEngine::PhosphorEngine
            PhosphorScreens::Runtime
    )
    add_test(NAME ${_name} COMMAND ${_name})
    phosphor_apply_test_isolation(${_name})
    set_tests_properties(${_name} PROPERTIES LABELS "phosphortileengine")
endfunction()

pte_add_test(test_autotile_resize_dod test_autotile_resize_dod.cpp)
pte_add_test(test_autotile_minsize test_autotile_minsize.cpp)
pte_add_test(test_autotile_focus_seed test_autotile_focus_seed.cpp)
pte_add_test(test_autotile_background test_autotile_background.cpp)
pte_add_test(test_autotile_retile_screens test_autotile_retile_screens.cpp)
# glibc overwrites freed memory, so a read of it fails in each run.
phosphor_append_test_environment(test_autotile_retile_screens "MALLOC_PERTURB_=165")
phosphor_append_test_environment(test_autotile_minsize "MALLOC_PERTURB_=165")
pte_add_test(test_overflow_manager test_overflow_manager.cpp)

pte_add_test(test_phosphortileengine_benchmark test_phosphortileengine_benchmark.cpp)
set_property(TEST test_phosphortileengine_benchmark APPEND PROPERTY LABELS "benchmark")
