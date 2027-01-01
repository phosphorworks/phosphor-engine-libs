# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# The library tree of the firewall fixture: an engine that reaches a registry
# through a contract library, as the engines reach phosphor-libs, and a
# runtime for the placement module firewall. Both firewalls of
# cmake/PhosphorEngineFirewalls.cmake guard them.

project(FixtureLib LANGUAGES CXX)

include("${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorLinkFirewall.cmake")
include("${PHOSPHOR_ENGINE_LIBS_CMAKE_DIR}/PhosphorEngineFirewalls.cmake")

# Stand-ins for Qt's imported targets, with Qt's names.
add_library(Qt6::Qml INTERFACE IMPORTED)
add_library(Qt6::QuickPrivate INTERFACE IMPORTED)
add_library(Qt6::Core INTERFACE IMPORTED)

add_library(fixture_registry INTERFACE)
target_link_libraries(fixture_registry INTERFACE Qt6::Core)
add_library(fixture_contract INTERFACE)
target_link_libraries(fixture_contract INTERFACE fixture_registry)
add_library(fixture_engine STATIC "${CMAKE_BINARY_DIR}/empty.cpp")
target_link_libraries(fixture_engine PUBLIC fixture_contract)
add_library(fixture_runtime STATIC "${CMAKE_BINARY_DIR}/empty.cpp")
target_link_libraries(fixture_runtime PUBLIC fixture_engine)
target_include_directories(fixture_runtime PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")

if(FIXTURE_CASE STREQUAL "engine_qml")
    target_link_libraries(fixture_registry INTERFACE Qt6::Qml)
elseif(FIXTURE_CASE STREQUAL "engine_quick_private")
    target_link_libraries(fixture_engine PRIVATE Qt6::QuickPrivate)
endif()

set(_engines fixture_engine)
if(FIXTURE_CASE STREQUAL "engine_unmatched")
    list(APPEND _engines FixtureRenamedEngine)
endif()
phosphor_engine_qml_firewall(${_engines})
phosphor_placement_module_firewall(fixture_runtime)

if(FIXTURE_CASE MATCHES "^multi_")
    add_library(fixture_engine_second STATIC "${CMAKE_BINARY_DIR}/empty.cpp")
    target_link_libraries(fixture_engine_second PUBLIC fixture_contract)
    add_library(fixture_runtime_second STATIC "${CMAKE_BINARY_DIR}/empty.cpp")
    target_link_libraries(fixture_runtime_second PUBLIC fixture_engine_second)
    target_include_directories(fixture_runtime_second PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    if(FIXTURE_CASE STREQUAL "multi_engine_qml")
        target_link_libraries(fixture_engine_second PRIVATE Qt6::Qml)
    endif()
    phosphor_engine_qml_firewall(fixture_engine_second)
    phosphor_placement_module_firewall(fixture_runtime_second)
endif()
