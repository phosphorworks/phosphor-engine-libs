# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# The app of the firewall fixture. FIXTURE_CASE picks the link or include
# directory that the app adds (../CMakeLists.txt lists the cases).

cmake_minimum_required(VERSION 3.25)
project(FixtureApp LANGUAGES CXX)

set(_source "${CMAKE_BINARY_DIR}/empty.cpp")
file(WRITE "${_source}" "")
add_library(app_core STATIC "${_source}")

if(FIXTURE_CASE STREQUAL "module_app_inherited")
    include_directories("${CMAKE_CURRENT_SOURCE_DIR}/app-include")
endif()

# The library tree, as CPM adds it: its build directory below _deps.
add_subdirectory(lib "${CMAKE_BINARY_DIR}/_deps/fixturelib-build")

if(FIXTURE_CASE STREQUAL "module_app_link")
    target_link_libraries(fixture_runtime PRIVATE app_core)
elseif(FIXTURE_CASE STREQUAL "module_app_include")
    target_include_directories(fixture_runtime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/app-include")
elseif(FIXTURE_CASE STREQUAL "multi_module_app_link")
    target_link_libraries(fixture_runtime_second PRIVATE app_core)
endif()
