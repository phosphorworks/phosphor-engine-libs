# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later

# PhosphorEngineRules unit tests. Headless: every suite uses
# QTEST_GUILESS_MAIN, so no platform plugin is loaded.

find_package(Qt6 REQUIRED COMPONENTS Test)

# Shared test isolation: a private D-Bus session and a per-target XDG sandbox.
# The module lives in phosphor-libs, which names its cmake/ directory in
# PHOSPHOR_LIBS_CMAKE_DIR. The guard covers a standalone configure of this
# library directory, where nothing has set it.
if(PHOSPHOR_LIBS_CMAKE_DIR AND EXISTS "${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake")
    include(${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake)
else()
    # Stand-ins so the call sites below need no guard of their own.
    # phosphor_append_test_environment is reproduced EXACTLY; the isolation
    # helper degrades to nothing without the module.
    function(phosphor_apply_test_isolation _target)
    endfunction()
    function(phosphor_append_test_environment _test_name)
        set_property(TEST ${_test_name} APPEND PROPERTY ENVIRONMENT ${ARGN})
    endfunction()
endif()

function(phosphorenginerules_add_test _name)
    add_executable(${_name} ${_name}.cpp)
    set_target_properties(${_name} PROPERTIES AUTOMOC ON)
    target_include_directories(${_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(${_name}
        PRIVATE
            Qt6::Test
            Qt6::Core
            PhosphorRules::PhosphorRules
            PhosphorEngineRules::PhosphorEngineRules
    )
    add_test(NAME ${_name} COMMAND ${_name})
    phosphor_apply_test_isolation(${_name})
    # APPEND, never a bare SET: a SET would drop the XDG sandbox that
    # phosphor_apply_test_isolation just installed.
    phosphor_append_test_environment(${_name} "QT_LOGGING_RULES=org.phosphor.rule.*=false")
    set_property(TEST ${_name} APPEND PROPERTY LABELS "phosphorenginerules")
endfunction()

phosphorenginerules_add_test(test_registration)
phosphorenginerules_add_test(test_matchfields)
phosphorenginerules_add_test(test_actionregistry)
phosphorenginerules_add_test(test_ruleaction)
phosphorenginerules_add_test(test_ruleaction_contextbools)
phosphorenginerules_add_test(test_ruleaction_tilingparams)
phosphorenginerules_add_test(test_ruleaction_placement)
phosphorenginerules_add_test(test_contextrulebridge)
# Slicers for the exclusion rule subsets that the snap engine and a
# compositor's gates bind to their evaluators.
phosphorenginerules_add_test(test_exclusionrules)
phosphorenginerules_add_test(test_enginerules_dod)
target_link_libraries(test_enginerules_dod PRIVATE ${CMAKE_DL_LIBS})
phosphorenginerules_add_test(test_enginerules_benchmark)
set_property(TEST test_enginerules_benchmark APPEND PROPERTY LABELS "benchmark")
