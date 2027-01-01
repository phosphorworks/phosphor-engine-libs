# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# What the engine libraries build from that is not in this repository: the
# phosphor-libs commit they build against, pinned to its archive by version,
# URL and SHA-256. The test suite also reads a pinned phosphor-shader-packs
# commit, builds the QML modules of a pinned phosphor-components commit for the
# tests that load the settings pages and the overlays, and runs a pinned glslang
# release. This file is the only place the pins live. The phosphor-libs
# tree pins its own third-party sources (Luau, jsoncons) in its
# cmake/PhosphorDependencies.cmake, at the commit pinned here.
#
# An app that adds this tree as a subproject has added
# phosphor-libs already, from its own pin, and phosphor_engine_libs_add_phosphor_libs()
# then uses that tree and fetches nothing. The app's pin wins.
#
# How phosphor-libs is obtained otherwise, in order:
#
#   1. PHOSPHOR_DEPS_ARCHIVES names a directory holding the archives under their
#      FILE names: this one and the library tree's. Each is checked against its
#      SHA-256 and extracted into the build tree. Nothing is downloaded and CPM
#      is never loaded.
#   2. PHOSPHOR_LIBS_GIT_REF names a branch, tag or commit. CPM clones
#      phosphor-libs at that ref instead of the pinned archive
#      (-DPHOSPHOR_LIBS_GIT_REF=main).
#   3. Otherwise CPM.cmake (pinned by hash) downloads the pinned archive once
#      into CPM_SOURCE_CACHE, .cache/cpm at this repository's root unless the
#      cache variable or the environment variable says otherwise.
#
# CPM's own override applies to 2 and 3: -DCPM_phosphor-libs_SOURCE=<dir> builds
# a local checkout, such as the sibling ../phosphor-libs, in place of either.
#
# Script mode, for packagers and CI:
#
#   cmake -DPHOSPHOR_DEPS_FETCH=<dir> [-DPHOSPHOR_DEPS_FETCH_TESTS=ON] -P cmake/PhosphorEngineLibsDependencies.cmake
#
# downloads the phosphor-libs archive and every archive that tree pins into
# <dir>, so <dir> can be handed to PHOSPHOR_DEPS_ARCHIVES. With
# PHOSPHOR_DEPS_FETCH_TESTS it also downloads the archives only the test suites
# of this tree and of that tree read, for an offline build that runs the tests.
#
# Bumping the pin: change its VERSION, URL, FILE and SHA256 together, with the
# hash taken from a download you checked.

include_guard(GLOBAL)

# The address that serves the phosphor-works repositories. Each pin of one of
# them names its archive under this address. With -DPHOSPHOR_FORGE=<url>, a
# build fetches from another address that serves the same archives, such as
# the organization under a new name. The pin files of the pinned libraries
# read the same variable. workspace/tools/sync writes the default.
if(NOT PHOSPHOR_FORGE)
    set(PHOSPHOR_FORGE "https://github.com/phosphorworks")
endif()

# ─── Pins ────────────────────────────────────────────────────────────────────
set(PHOSPHOR_ENGINE_LIBS_DEPS phosphor-libs)

# The phosphor-libs commit (LGPL-2.1-or-later, phosphorworks/phosphor-libs)
# the engine libraries build against. A commit, not a release, so VERSION is the
# commit hash.
set(PHOSPHOR_ENGINE_LIBS_DEP_phosphor-libs_VERSION "a58857c2ad0ffcc9475e7ab87409c53766544bc9")
set(PHOSPHOR_ENGINE_LIBS_DEP_phosphor-libs_URL "${PHOSPHOR_FORGE}/phosphor-libs/archive/a58857c2ad0ffcc9475e7ab87409c53766544bc9.tar.gz")
set(PHOSPHOR_ENGINE_LIBS_DEP_phosphor-libs_FILE "phosphor-libs-a58857c2ad0ffcc9475e7ab87409c53766544bc9.tar.gz")
set(PHOSPHOR_ENGINE_LIBS_DEP_phosphor-libs_SHA256 "9c83472df9601f4fe20ac068e3d3a04e12133090f0943455ecc9564b929a6c51")

# Test dependencies: read or built by the test suite and by nothing that is
# built or installed, so fetched only when this repository's tests are built,
# and not part of PHOSPHOR_ENGINE_LIBS_DEPS. A packaging build that skips the
# tests never needs these.
set(PHOSPHOR_ENGINE_LIBS_TEST_DEPS phosphor-shader-packs phosphor-components)

# The shader packs (LGPL-2.1-or-later with some GPL-3.0-or-later shaders,
# phosphorworks/phosphor-shader-packs), whose shared contracts the
# phosphor-pack-validate tests build their fixture packs on. A commit, not a
# release, so VERSION is the commit hash.
set(PHOSPHOR_ENGINE_LIBS_DEP_phosphor-shader-packs_VERSION "d169d3ca3213acb2ccdfd3608eb3fb12663e199c")
set(PHOSPHOR_ENGINE_LIBS_DEP_phosphor-shader-packs_URL "${PHOSPHOR_FORGE}/phosphor-shader-packs/archive/d169d3ca3213acb2ccdfd3608eb3fb12663e199c.tar.gz")
set(PHOSPHOR_ENGINE_LIBS_DEP_phosphor-shader-packs_FILE "phosphor-shader-packs-d169d3ca3213acb2ccdfd3608eb3fb12663e199c.tar.gz")
set(PHOSPHOR_ENGINE_LIBS_DEP_phosphor-shader-packs_SHA256 "2f8b6b149d38b99062cb05a27c44689505258875072b4b22fe0e0852ab89df40")

# The components (LGPL-2.1-or-later, phosphorworks/phosphor-components), whose
# Phosphor.Components and Phosphor.Design QML modules the tests of the overlays
# and of the placement settings build, so that every file compiles. It pins the
# same phosphor-libs commit as this file. A commit, not a release, so VERSION is
# the commit hash.
set(PHOSPHOR_ENGINE_LIBS_DEP_phosphor-components_VERSION "8ef1f9c1a68c6c1615eca246bec34a6efe99350b")
set(PHOSPHOR_ENGINE_LIBS_DEP_phosphor-components_URL "${PHOSPHOR_FORGE}/phosphor-components/archive/8ef1f9c1a68c6c1615eca246bec34a6efe99350b.tar.gz")
set(PHOSPHOR_ENGINE_LIBS_DEP_phosphor-components_FILE "phosphor-components-8ef1f9c1a68c6c1615eca246bec34a6efe99350b.tar.gz")
set(PHOSPHOR_ENGINE_LIBS_DEP_phosphor-components_SHA256 "21cdf7c8a3cd9f7baa2748e61d2cc40dd52d8b4bb033427f45531310cabec05e")

# glslang's prebuilt tools, a test-time program and not a source dependency:
# phosphor-pack-validate runs glslangValidator to compile the compositor's
# stages. Khronos publishes a Linux build for x86-64 only. See
# phosphor_engine_libs_put_glslang_on_test_path().
set(PHOSPHOR_ENGINE_LIBS_GLSLANG_VERSION "16.6.0")
set(PHOSPHOR_ENGINE_LIBS_GLSLANG_URL
    "https://github.com/KhronosGroup/glslang/releases/download/16.6.0/glslang-16.6.0-linux-x86_64-release.tar.gz")
set(PHOSPHOR_ENGINE_LIBS_GLSLANG_SHA256 "2c34071f56ecf39d16233294d3739cf43f981fd39080f2fd9dccb782101191ce")

# CPM.cmake itself, the same release phosphor-libs pins, so that tree uses
# this copy.
set(PHOSPHOR_CPM_VERSION "0.43.2")
set(PHOSPHOR_CPM_SHA256 "49a3bef91ceb65bb66d57255e12d1ffd22abc2f6408fa9fe4534c544a2f232aa")

get_filename_component(_PHOSPHOR_ENGINE_LIBS_DEPS_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

# _phosphor_engine_libs_extract(<archive> <dest> <stamp>): <archive> unpacked into
# <dest> with its single top-level directory removed. The stamp is written after
# the extraction finishes, so one cut short is redone next time.
function(_phosphor_engine_libs_extract archive dest stamp)
    if(EXISTS "${stamp}" AND IS_DIRECTORY "${dest}")
        return()
    endif()
    file(REMOVE_RECURSE "${dest}" "${dest}.tmp")
    file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${dest}.tmp")
    file(GLOB _top LIST_DIRECTORIES true "${dest}.tmp/*")
    list(LENGTH _top _count)
    if(_count EQUAL 1 AND IS_DIRECTORY "${_top}")
        file(RENAME "${_top}" "${dest}")
        file(REMOVE_RECURSE "${dest}.tmp")
    else()
        file(RENAME "${dest}.tmp" "${dest}")
    endif()
    file(TOUCH "${stamp}")
endfunction()

# _phosphor_engine_libs_download_file(<url> <file> <sha256> <hint> <limit>...): <url> as <file>.
# To a .part file, renamed only once its hash checks, so a broken download
# never sits under the real name. Three tries, because a network fault is often
# short. A wrong hash or an HTTP error such as 404 gets no second one. <hint>
# ends the message of a failed download, and <limit> is the time limit that
# file(DOWNLOAD) gets.
function(_phosphor_engine_libs_download_file url file sha256 hint)
    foreach(try RANGE 1 3)
        file(DOWNLOAD "${url}" "${file}.part" ${ARGN} STATUS status LOG log)
        list(GET status 0 code)
        if(code EQUAL 0 OR try EQUAL 3
           OR (code EQUAL 22 AND NOT log MATCHES "returned error: (403|408|429|5[0-9][0-9])"))
            break()
        endif()
        message(STATUS "Could not download ${url} (${status}). Trying again in 5 seconds")
        execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 5)
    endforeach()
    if(NOT code EQUAL 0)
        file(REMOVE "${file}.part")
        list(GET status 1 why)
        message(FATAL_ERROR "Could not download ${url}: ${why}. ${hint}")
    endif()
    file(SHA256 "${file}.part" have)
    if(NOT have STREQUAL sha256)
        file(REMOVE "${file}.part")
        message(FATAL_ERROR "${url} does not match its pin:\n  expected ${sha256}\n  got      ${have}")
    endif()
    file(RENAME "${file}.part" "${file}")
endfunction()

# ─── Script mode: download every archive ─────────────────────────────────────
if(CMAKE_SCRIPT_MODE_FILE)
    if(NOT PHOSPHOR_DEPS_FETCH)
        message(FATAL_ERROR "usage: cmake -DPHOSPHOR_DEPS_FETCH=<dir> -P ${CMAKE_CURRENT_LIST_FILE}")
    endif()
    get_filename_component(_dir "${PHOSPHOR_DEPS_FETCH}" ABSOLUTE)
    file(MAKE_DIRECTORY "${_dir}")
    set(_name phosphor-libs)
    set(_file "${_dir}/${PHOSPHOR_ENGINE_LIBS_DEP_${_name}_FILE}")
    set(_have "")
    if(EXISTS "${_file}")
        file(SHA256 "${_file}" _have)
    endif()
    if(NOT _have STREQUAL PHOSPHOR_ENGINE_LIBS_DEP_${_name}_SHA256)
        message(STATUS "Downloading ${PHOSPHOR_ENGINE_LIBS_DEP_${_name}_URL}")
        _phosphor_engine_libs_download_file("${PHOSPHOR_ENGINE_LIBS_DEP_${_name}_URL}" "${_file}"
            "${PHOSPHOR_ENGINE_LIBS_DEP_${_name}_SHA256}"
            "Run the script again: it keeps the archives that it has." INACTIVITY_TIMEOUT 60)
    endif()
    message(STATUS "${PHOSPHOR_ENGINE_LIBS_DEP_${_name}_FILE}: ok")
    if(PHOSPHOR_DEPS_FETCH_TESTS)
        foreach(_test_name IN LISTS PHOSPHOR_ENGINE_LIBS_TEST_DEPS)
            set(_test_file "${_dir}/${PHOSPHOR_ENGINE_LIBS_DEP_${_test_name}_FILE}")
            set(_have "")
            if(EXISTS "${_test_file}")
                file(SHA256 "${_test_file}" _have)
            endif()
            if(NOT _have STREQUAL PHOSPHOR_ENGINE_LIBS_DEP_${_test_name}_SHA256)
                message(STATUS "Downloading ${PHOSPHOR_ENGINE_LIBS_DEP_${_test_name}_URL}")
                _phosphor_engine_libs_download_file("${PHOSPHOR_ENGINE_LIBS_DEP_${_test_name}_URL}" "${_test_file}"
                    "${PHOSPHOR_ENGINE_LIBS_DEP_${_test_name}_SHA256}"
                    "Run the script again: it keeps the archives that it has." INACTIVITY_TIMEOUT 60)
            endif()
            message(STATUS "${PHOSPHOR_ENGINE_LIBS_DEP_${_test_name}_FILE}: ok")
        endforeach()
    endif()
    # The library tree's own pins, read from the pinned tree itself.
    set(_libs_tmp "${_dir}/.phosphor-libs-${PHOSPHOR_ENGINE_LIBS_DEP_phosphor-libs_VERSION}")
    _phosphor_engine_libs_extract("${_file}" "${_libs_tmp}" "${_libs_tmp}.stamp")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DPHOSPHOR_DEPS_FETCH=${_dir}"
                "-DPHOSPHOR_FORGE=${PHOSPHOR_FORGE}"
                "-DPHOSPHOR_DEPS_FETCH_TESTS=${PHOSPHOR_DEPS_FETCH_TESTS}"
                -P "${_libs_tmp}/cmake/PhosphorDependencies.cmake"
        RESULT_VARIABLE _rc)
    file(REMOVE_RECURSE "${_libs_tmp}" "${_libs_tmp}.stamp")
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "Fetching the archives phosphor-libs ${PHOSPHOR_ENGINE_LIBS_DEP_phosphor-libs_VERSION} pins failed")
    endif()
    return()
endif()

# ─── Configure mode ──────────────────────────────────────────────────────────

# A package build that builds phosphor-libs on its own, from the commit pinned
# above, turns this on: the engine libraries then link that installed
# phosphor-libs, and the tree is not built. Each library finds the packages it
# links itself. The Nix package does this (nix/package.nix), so that
# phosphor-libs is a derivation of its own, which CI caches. Nothing checks the
# commit of the installed libraries: the build that installs them must take the
# pin from this file.
option(PHOSPHOR_LIBS_INSTALLED
    "Link an installed phosphor-libs, built from the pinned commit, instead of building the pinned tree" OFF)

# phosphor_engine_libs_add_phosphor_libs()
#
# Makes the phosphor-libs targets available, and leaves PHOSPHOR_LIBS_SOURCE_DIR
# naming the tree in use. A macro, so CPM loads and sets its variables in the
# caller's scope: call it from the top-level CMakeLists. With
# PHOSPHOR_LIBS_INSTALLED it only unpacks the pinned tree, for its CMake
# modules (the install functions and the test helpers), and adds no target.
macro(phosphor_engine_libs_add_phosphor_libs)
    # Asked of a target, not of PHOSPHOR_LIBS_CMAKE_DIR: that is a cache entry,
    # so it outlives the configure that set it, and a reconfigure would take a
    # stale one for a tree that is not added this time.
    if(TARGET PhosphorIpc)
        # An app added phosphor-libs before this tree, from its own pin.
    elseif(PHOSPHOR_DEPS_ARCHIVES)
        set(_pel_archive "${PHOSPHOR_DEPS_ARCHIVES}/${PHOSPHOR_ENGINE_LIBS_DEP_phosphor-libs_FILE}")
        if(NOT EXISTS "${_pel_archive}")
            message(FATAL_ERROR
                "PHOSPHOR_DEPS_ARCHIVES is ${PHOSPHOR_DEPS_ARCHIVES}, which has no ${PHOSPHOR_ENGINE_LIBS_DEP_phosphor-libs_FILE}. "
                "Fill it with cmake -DPHOSPHOR_DEPS_FETCH=<dir> -P cmake/PhosphorEngineLibsDependencies.cmake")
        endif()
        file(SHA256 "${_pel_archive}" _pel_have)
        if(NOT _pel_have STREQUAL PHOSPHOR_ENGINE_LIBS_DEP_phosphor-libs_SHA256)
            message(FATAL_ERROR "${_pel_archive} does not match its pin:\n"
                                "  expected ${PHOSPHOR_ENGINE_LIBS_DEP_phosphor-libs_SHA256}\n  got      ${_pel_have}")
        endif()
        set(_pel_root "${CMAKE_BINARY_DIR}/_phosphor_deps")
        set(_pel_dest "${_pel_root}/phosphor-libs-${PHOSPHOR_ENGINE_LIBS_DEP_phosphor-libs_VERSION}")
        _phosphor_engine_libs_extract("${_pel_archive}" "${_pel_dest}"
            "${_pel_root}/.phosphor-libs-${PHOSPHOR_ENGINE_LIBS_DEP_phosphor-libs_VERSION}-${_pel_have}")
        if(PHOSPHOR_LIBS_INSTALLED)
            set(PHOSPHOR_LIBS_CMAKE_DIR "${_pel_dest}/cmake")
        else()
            add_subdirectory("${_pel_dest}" "${CMAKE_BINARY_DIR}/_deps/phosphor-libs-build")
        endif()
    else()
        if(NOT COMMAND CPMAddPackage)
            if(NOT DEFINED CPM_SOURCE_CACHE AND NOT DEFINED ENV{CPM_SOURCE_CACHE})
                set(CPM_SOURCE_CACHE "${_PHOSPHOR_ENGINE_LIBS_DEPS_ROOT}/.cache/cpm" CACHE PATH
                    "Where CPM.cmake keeps downloaded packages, shared by every build directory")
            endif()
            if(DEFINED CPM_SOURCE_CACHE)
                set(_pel_cpm "${CPM_SOURCE_CACHE}/cpm/CPM_${PHOSPHOR_CPM_VERSION}.cmake")
            else()
                set(_pel_cpm "$ENV{CPM_SOURCE_CACHE}/cpm/CPM_${PHOSPHOR_CPM_VERSION}.cmake")
            endif()
            set(_pel_cpm_have "")
            if(EXISTS "${_pel_cpm}")
                file(SHA256 "${_pel_cpm}" _pel_cpm_have)
            endif()
            if(NOT _pel_cpm_have STREQUAL PHOSPHOR_CPM_SHA256)
                _phosphor_engine_libs_download_file(
                    "https://github.com/cpm-cmake/CPM.cmake/releases/download/v${PHOSPHOR_CPM_VERSION}/CPM.cmake"
                    "${_pel_cpm}" "${PHOSPHOR_CPM_SHA256}"
                    "Configure with network access once, or pass -DPHOSPHOR_DEPS_ARCHIVES=<dir>."
                    TIMEOUT 60)
            endif()
            include("${_pel_cpm}")
        endif()
        set(PHOSPHOR_LIBS_GIT_REF "" CACHE STRING
            "Build phosphor-libs from this git branch, tag or commit instead of the pinned archive. Empty: the pin")
        set(_pel_download_only)
        if(PHOSPHOR_LIBS_INSTALLED)
            set(_pel_download_only DOWNLOAD_ONLY YES)
        endif()
        if(PHOSPHOR_LIBS_GIT_REF)
            CPMAddPackage(NAME phosphor-libs
                          GIT_REPOSITORY "${PHOSPHOR_FORGE}/phosphor-libs.git"
                          GIT_TAG "${PHOSPHOR_LIBS_GIT_REF}"
                          GIT_SHALLOW NO
                          ${_pel_download_only})
        else()
            CPMAddPackage(NAME phosphor-libs
                          URL "${PHOSPHOR_ENGINE_LIBS_DEP_phosphor-libs_URL}"
                          URL_HASH SHA256=${PHOSPHOR_ENGINE_LIBS_DEP_phosphor-libs_SHA256}
                          ${_pel_download_only})
        endif()
        if(PHOSPHOR_LIBS_INSTALLED)
            set(PHOSPHOR_LIBS_CMAKE_DIR "${phosphor-libs_SOURCE_DIR}/cmake")
        endif()
    endif()
    if(NOT PHOSPHOR_LIBS_CMAKE_DIR)
        message(FATAL_ERROR "The phosphor-libs tree did not set PHOSPHOR_LIBS_CMAKE_DIR. It is older than the "
                            "commit cmake/PhosphorEngineLibsDependencies.cmake pins.")
    endif()
    get_filename_component(PHOSPHOR_LIBS_SOURCE_DIR "${PHOSPHOR_LIBS_CMAKE_DIR}/.." ABSOLUTE)
endmacro()

# phosphor_engine_libs_fetch_test_dependency(<name>)
#
# Makes the pinned test archive <name> (one of PHOSPHOR_ENGINE_LIBS_TEST_DEPS)
# available and sets <name>_SOURCE_DIR in the caller's scope to its unpacked
# tree, with its single top-level directory removed. Call it after
# phosphor_engine_libs_add_phosphor_libs(), which loads CPM.
function(phosphor_engine_libs_fetch_test_dependency name)
    if(NOT name IN_LIST PHOSPHOR_ENGINE_LIBS_TEST_DEPS)
        message(FATAL_ERROR "phosphor_engine_libs_fetch_test_dependency: '${name}' is not pinned in "
                            "${CMAKE_CURRENT_FUNCTION_LIST_FILE}")
    endif()
    set(_version "${PHOSPHOR_ENGINE_LIBS_DEP_${name}_VERSION}")
    set(_sha "${PHOSPHOR_ENGINE_LIBS_DEP_${name}_SHA256}")
    if(PHOSPHOR_DEPS_ARCHIVES)
        set(_archive "${PHOSPHOR_DEPS_ARCHIVES}/${PHOSPHOR_ENGINE_LIBS_DEP_${name}_FILE}")
        if(NOT EXISTS "${_archive}")
            message(FATAL_ERROR
                "PHOSPHOR_DEPS_ARCHIVES is ${PHOSPHOR_DEPS_ARCHIVES}, which has no ${PHOSPHOR_ENGINE_LIBS_DEP_${name}_FILE}. "
                "Fill it with cmake -DPHOSPHOR_DEPS_FETCH=<dir> -DPHOSPHOR_DEPS_FETCH_TESTS=ON "
                "-P cmake/PhosphorEngineLibsDependencies.cmake")
        endif()
        file(SHA256 "${_archive}" _have)
        if(NOT _have STREQUAL _sha)
            message(FATAL_ERROR "${_archive} does not match its pin:\n  expected ${_sha}\n  got      ${_have}")
        endif()
        set(_root "${CMAKE_BINARY_DIR}/_phosphor_deps")
        set(_dest "${_root}/${name}-${_version}")
        _phosphor_engine_libs_extract("${_archive}" "${_dest}" "${_root}/.${name}-${_version}-${_sha}")
        set(${name}_SOURCE_DIR "${_dest}" PARENT_SCOPE)
        return()
    endif()
    CPMAddPackage(NAME ${name} VERSION ${_version}
                  URL "${PHOSPHOR_ENGINE_LIBS_DEP_${name}_URL}"
                  URL_HASH SHA256=${_sha}
                  DOWNLOAD_ONLY YES)
    set(${name}_SOURCE_DIR "${${name}_SOURCE_DIR}" PARENT_SCOPE)
endfunction()

# phosphor_engine_libs_put_glslang_on_test_path(<test>...)
#
# Puts a directory holding glslangValidator at the front of PATH for each named
# test, for the tests that run phosphor-pack-validate, which looks it up on
# PATH. The directory is PHOSPHOR_GLSLANG_DIR when that is set. Otherwise, on an
# x86-64 Linux host and outside an offline build (which must not download), it
# is Khronos's release build pinned above, fetched with CPM. Anywhere else PATH
# is left alone: the system's glslang package then has to be installed, and the
# tests that need it fail or skip and say so when it is not.
function(phosphor_engine_libs_put_glslang_on_test_path)
    set(PHOSPHOR_GLSLANG_DIR "" CACHE PATH
        "Directory with glslangValidator for the shader tests. Empty: the pinned release, or PATH")
    get_property(_dir GLOBAL PROPERTY _phosphor_engine_libs_glslang_dir)
    get_property(_resolved GLOBAL PROPERTY _phosphor_engine_libs_glslang_resolved)
    if(NOT _resolved)
        set(_dir "${PHOSPHOR_GLSLANG_DIR}")
        if(NOT _dir AND NOT PHOSPHOR_DEPS_ARCHIVES AND CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux"
           AND CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
            CPMAddPackage(NAME glslang-tools VERSION ${PHOSPHOR_ENGINE_LIBS_GLSLANG_VERSION}
                          URL "${PHOSPHOR_ENGINE_LIBS_GLSLANG_URL}"
                          URL_HASH SHA256=${PHOSPHOR_ENGINE_LIBS_GLSLANG_SHA256}
                          DOWNLOAD_ONLY YES)
            set(_dir "${glslang-tools_SOURCE_DIR}/bin")
        endif()
        set_property(GLOBAL PROPERTY _phosphor_engine_libs_glslang_dir "${_dir}")
        set_property(GLOBAL PROPERTY _phosphor_engine_libs_glslang_resolved TRUE)
    endif()
    if(NOT _dir)
        return()
    endif()
    foreach(_test IN LISTS ARGN)
        set_property(TEST ${_test} APPEND PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_dir}")
    endforeach()
endfunction()
