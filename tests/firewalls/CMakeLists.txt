# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# The firewalls of this tree (cmake/PhosphorEngineFirewalls.cmake) on a
# fixture: an app that adds a library tree the way CPM does, with its build
# directory below _deps. The library tree applies the two firewalls to its
# fixture targets. Each case configures the fixture with one link or include
# directory. A case that breaks a rule must fail the configure with the
# firewall's message, and the clean case must configure.

include("${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake")

set(_phosphor_engine_firewall_cases
    # case                 expected output
    clean                  ""
    engine_qml             "Firewall engine-qml: fixture_engine reaches Qt6::Qml, which matches the forbidden pattern .*fixture_engine -> fixture_contract -> fixture_registry -> Qt6::Qml"
    engine_quick_private   "Firewall engine-qml: fixture_engine reaches Qt6::QuickPrivate, which matches the forbidden pattern"
    engine_unmatched       "Firewall engine-qml: no target is named FixtureRenamedEngine"
    module_app_link        "Firewall placement-module: fixture_runtime reaches app_core, which is a target of the app"
    module_app_include     "Firewall placement-module: fixture_runtime compiles with the include directory .*/fixture/app-include, which is a directory of the app"
    module_app_inherited   "Firewall placement-module: fixture_runtime compiles with the include directory .*/fixture/app-include, which is a directory of the app"
    multi_clean            ""
    multi_engine_qml       "Firewall engine-qml-1: fixture_engine_second reaches Qt6::Qml, which matches the forbidden pattern"
    multi_module_app_link  "Firewall placement-module-1: fixture_runtime_second reaches app_core, which is a target of the app"
)
while(_phosphor_engine_firewall_cases)
    list(POP_FRONT _phosphor_engine_firewall_cases _case _expected)
    set(_test phosphor_engine_firewall_${_case})
    add_test(NAME ${_test}
        COMMAND ${CMAKE_COMMAND} -E env --unset=CMAKE_PREFIX_PATH
            ${CMAKE_COMMAND} --fresh -S "${CMAKE_CURRENT_SOURCE_DIR}/fixture"
                -B "${CMAKE_CURRENT_BINARY_DIR}/work/${_case}" -G "${CMAKE_GENERATOR}"
                "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}" "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
                "-DPHOSPHOR_LIBS_CMAKE_DIR=${PHOSPHOR_LIBS_CMAKE_DIR}"
                "-DPHOSPHOR_ENGINE_LIBS_CMAKE_DIR=${PROJECT_SOURCE_DIR}/cmake"
                "-DFIXTURE_CASE=${_case}"
    )
    if(_expected)
        # CMake wraps the lines of an error message at a space.
        string(REPLACE " " "[ \n]+" _expected "${_expected}")
        set_tests_properties(${_test} PROPERTIES PASS_REGULAR_EXPRESSION "${_expected}")
    else()
        set_tests_properties(${_test} PROPERTIES FAIL_REGULAR_EXPRESSION "Firewall")
    endif()
    set_tests_properties(${_test} PROPERTIES LABELS firewall)
    phosphor_apply_command_test_isolation(${_test})
endwhile()
