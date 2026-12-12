# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# phosphor_engine_libs_apply_test_qml_runtime_fixes()
#
# Gives each test program of this tree the QML runtime fixes that an app
# applies in its main() (PhosphorPaths::applyQmlRuntimeFixes()). Qt 6.8 to
# 6.12.1 can destroy the JavaScript wrapper of a live object during an
# incremental collection of the QML engine (QTBUG-152364). A QML test then
# reads a member of a live object as undefined ("Cannot find member data")
# and fails in some runs only. Below Qt 6.12.2 the fixes turn the incremental
# collection off. From Qt 6.12.2 they do nothing.
#
# A test program is an executable that this configure declares in a tests/
# directory at any depth, as for phosphor_share_test_pch(). The function links
# PhosphorEngineLibsTestQmlRuntime.cpp into each one that links Qt Qml or Qt
# Quick, directly or through other targets. That source applies the fixes before
# main().
#
# Call it from the root CMakeLists.txt after every test is declared. A target
# declared after the call does not get the fixes.

include_guard(GLOBAL)

set(_phosphor_engine_libs_test_qml_runtime_source "${CMAKE_CURRENT_LIST_DIR}/PhosphorEngineLibsTestQmlRuntime.cpp" CACHE INTERNAL "")

# Appends every target declared in <dir> and its subdirectories to <out>.
function(_phosphor_engine_libs_targets_below dir out)
    get_property(_targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
    get_property(_subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
    foreach(_sub IN LISTS _subdirs)
        _phosphor_engine_libs_targets_below("${_sub}" _below)
        list(APPEND _targets ${_below})
    endforeach()
    set(${out} ${_targets} PARENT_SCOPE)
endfunction()

# Sets <out> to TRUE when <target> links Qt Qml or Qt Quick, directly or
# through other targets.
function(_phosphor_engine_libs_links_qml target out)
    set(_queue ${target})
    set(_seen)
    # Not while(_queue): if() reads a list that ends in a name such as
    # Foo-NOTFOUND as false.
    while(NOT "${_queue}" STREQUAL "")
        list(POP_FRONT _queue _item)
        if(_item IN_LIST _seen OR NOT TARGET "${_item}")
            continue()
        endif()
        list(APPEND _seen "${_item}")
        if(_item MATCHES "^Qt6?::(Qml|Quick)")
            set(${out} TRUE PARENT_SCOPE)
            return()
        endif()
        set(_links)
        get_target_property(_interface "${_item}" INTERFACE_LINK_LIBRARIES)
        if(_interface)
            list(APPEND _links ${_interface})
        endif()
        get_target_property(_imported "${_item}" IMPORTED)
        if(NOT _imported)
            get_target_property(_own "${_item}" LINK_LIBRARIES)
            if(_own)
                list(APPEND _links ${_own})
            endif()
        endif()
        # A generator expression is searched for target names, such as
        # Qt6::Quick in $<LINK_ONLY:Qt6::Quick>.
        foreach(_link IN LISTS _links)
            string(REGEX MATCHALL "[A-Za-z0-9_.+-]+(::[A-Za-z0-9_.+-]+)*" _names "${_link}")
            list(APPEND _queue ${_names})
        endforeach()
    endwhile()
    set(${out} FALSE PARENT_SCOPE)
endfunction()

function(phosphor_engine_libs_apply_test_qml_runtime_fixes)
    set(_fixes "${PROJECT_NAME}_test_qml_runtime")
    _phosphor_engine_libs_targets_below("${CMAKE_CURRENT_SOURCE_DIR}" _targets)
    set(_linked 0)
    foreach(_target IN LISTS _targets)
        get_target_property(_type ${_target} TYPE)
        get_target_property(_dir ${_target} SOURCE_DIR)
        # Relative, so that a checkout under a folder named tests does not
        # make every program a test.
        file(RELATIVE_PATH _dir "${CMAKE_CURRENT_SOURCE_DIR}" "${_dir}")
        if(NOT _type STREQUAL "EXECUTABLE" OR NOT _dir MATCHES "(^|/)tests(/|$)")
            continue()
        endif()
        _phosphor_engine_libs_links_qml(${_target} _qml)
        if(NOT _qml)
            continue()
        endif()
        if(NOT TARGET ${_fixes})
            # A build against an installed phosphor-libs finds PhosphorPaths
            # only in the directories of the libraries that link it.
            if(NOT TARGET PhosphorPaths::PhosphorPaths)
                find_package(PhosphorPaths CONFIG REQUIRED)
            endif()
            add_library(${_fixes} OBJECT "${_phosphor_engine_libs_test_qml_runtime_source}")
            target_link_libraries(${_fixes} PUBLIC PhosphorPaths::PhosphorPaths)
            # Its objects go into executables with and without -fPIE.
            set_target_properties(${_fixes} PROPERTIES POSITION_INDEPENDENT_CODE ON AUTOMOC OFF)
        endif()
        # Set the property, because target_link_libraries() with PRIVATE fails
        # on a target that uses the plain signature.
        set_property(TARGET ${_target} APPEND PROPERTY LINK_LIBRARIES ${_fixes})
        math(EXPR _linked "${_linked} + 1")
    endforeach()
    message(STATUS "QML runtime fixes (QTBUG-152364): linked into ${_linked} test programs")
endfunction()
