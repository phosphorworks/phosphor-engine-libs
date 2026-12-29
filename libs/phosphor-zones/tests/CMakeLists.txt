# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later

# PhosphorZones unit tests. Headless.

find_package(Qt6 REQUIRED COMPONENTS Test)

# Shared test isolation: a private D-Bus session plus a per-target XDG sandbox,
# so a test that writes into its user data dir writes into the sandbox. See
# phosphor-engine/tests/CMakeLists.txt for where the module comes from and why
# the stand-ins exist.
if(PHOSPHOR_LIBS_CMAKE_DIR AND EXISTS "${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake")
    include(${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake)
else()
    function(phosphor_apply_test_isolation _target)
    endfunction()
    function(phosphor_append_test_environment _test_name)
        set_property(TEST ${_test_name} APPEND PROPERTY ENVIRONMENT ${ARGN})
    endfunction()
endif()

function(phosphorzones_add_test _name)
    add_executable(${_name} ${ARGN})
    set_target_properties(${_name} PROPERTIES AUTOMOC ON)
    target_compile_features(${_name} PRIVATE cxx_std_23)
    target_link_libraries(${_name}
        PRIVATE
            Qt6::Test
            Qt6::Core
            PhosphorZones::PhosphorZones
    )
    add_test(NAME ${_name} COMMAND ${_name})
    phosphor_apply_test_isolation(${_name})
    set_tests_properties(${_name} PROPERTIES LABELS "phosphorzones")
endfunction()

phosphorzones_add_test(test_assignment_entry test_assignment_entry.cpp)
target_link_libraries(test_assignment_entry PRIVATE PhosphorEngineRules::PhosphorEngineRules PhosphorRules::PhosphorRules)
phosphorzones_add_test(test_scrollingtemplatestore_location test_scrollingtemplatestore_location.cpp)
phosphorzones_add_test(test_layoutregistry_refused_save test_layoutregistry_refused_save.cpp)
target_link_libraries(test_layoutregistry_refused_save PRIVATE PhosphorEngineRules::PhosphorEngineRules PhosphorRules::PhosphorRules)
phosphorzones_add_test(test_layoutregistry_save_undo test_layoutregistry_save_undo.cpp)
target_link_libraries(test_layoutregistry_save_undo PRIVATE PhosphorRules::PhosphorRules)
phosphorzones_add_test(test_layoutregistry_session test_layoutregistry_session.cpp)
target_link_libraries(test_layoutregistry_session PRIVATE PhosphorEngineRules::PhosphorEngineRules
                                                          PhosphorFsLoader::PhosphorFsLoader PhosphorRules::PhosphorRules)
phosphorzones_add_test(test_persistence_autoreload test_persistence_autoreload.cpp)
target_link_libraries(test_persistence_autoreload PRIVATE PhosphorEngineRules::PhosphorEngineRules
                                                          PhosphorFsLoader::PhosphorFsLoader PhosphorRules::PhosphorRules)
phosphorzones_add_test(test_zonegeometrytable test_zonegeometrytable.cpp)
phosphorzones_add_test(test_phosphorzones_benchmark test_phosphorzones_benchmark.cpp)
set_property(TEST test_phosphorzones_benchmark APPEND PROPERTY LABELS "benchmark")
