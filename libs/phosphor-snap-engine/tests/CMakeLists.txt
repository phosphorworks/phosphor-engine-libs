# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later

# PhosphorSnapEngine unit tests and microbenchmarks. Headless.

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

function(pse_add_test _name)
    add_executable(${_name} ${ARGN})
    set_target_properties(${_name} PROPERTIES AUTOMOC ON)
    target_compile_features(${_name} PRIVATE cxx_std_23)
    target_link_libraries(${_name}
        PRIVATE
            Qt6::Test
            Qt6::Core
            PhosphorSnapEngine::PhosphorSnapEngine
            PhosphorEngine::PhosphorEngine
    )
    add_test(NAME ${_name} COMMAND ${_name})
    phosphor_apply_test_isolation(${_name})
    set_tests_properties(${_name} PROPERTIES LABELS "phosphorsnapengine")
endfunction()

pse_add_test(test_snapstate_dod test_snapstate_dod.cpp)

pse_add_test(test_phosphorsnapengine_benchmark test_phosphorsnapengine_benchmark.cpp)
set_property(TEST test_phosphorsnapengine_benchmark APPEND PROPERTY LABELS "benchmark")
