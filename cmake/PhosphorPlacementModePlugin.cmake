# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# Helper for stamping and installing placement-engine seam plugins.

include_guard(GLOBAL)
if(NOT COMMAND phosphor_stamp_seam_plugin)
    if(PHOSPHOR_LIBS_CMAKE_DIR)
        include("${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorSuite.cmake")
    else()
        find_package(PhosphorPaths REQUIRED)
    endif()
endif()

# Configurable install destination for placement-engine plugins.
# When PHOSPHOR_EMBED_APP is set, empty installs to <libdir>/phosphor-works/<app>/plugins/placement-engine.
# Otherwise, empty installs to <qtplugindir>/phosphor-works/placement-engine.
set(PHOSPHOR_PLACEMENT_ENGINE_PLUGIN_INSTALL_DIR "" CACHE PATH
    "Install directory for placement-engine seam plugins. Empty uses the default.")

# phosphor_install_placement_mode_plugin(<target> OUTPUT_NAME <name>)
#
# Configures <target> as a placement-engine seam plugin (<name>.so) and stamps
# its ABI metadata with phosphor_stamp_seam_plugin(). Places the build output in
# PHOSPHOR_PLACEMENT_ENGINE_PLUGIN_OUTPUT_DIR and installs it with an $ORIGIN
# run path to the installed libraries.
function(phosphor_install_placement_mode_plugin target)
    cmake_parse_arguments(arg "" "OUTPUT_NAME" "" ${ARGN})
    if(arg_UNPARSED_ARGUMENTS OR NOT arg_OUTPUT_NAME)
        message(FATAL_ERROR
            "phosphor_install_placement_mode_plugin: <target> OUTPUT_NAME <name>, got: ${target} ${ARGN}")
    endif()

    set(_output_dir "${PHOSPHOR_PLACEMENT_ENGINE_PLUGIN_OUTPUT_DIR}")
    if(NOT _output_dir)
        set(_output_dir "${CMAKE_BINARY_DIR}/plugins/placement-engine")
    endif()

    set_target_properties(${target} PROPERTIES
        PREFIX ""
        OUTPUT_NAME "${arg_OUTPUT_NAME}"
        LIBRARY_OUTPUT_DIRECTORY "${_output_dir}"
        AUTOMOC ON
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
    )

    phosphor_stamp_seam_plugin(${target})
    _phosphor_install_dirs()
    get_property(_suite GLOBAL PROPERTY PHOSPHOR_SUITE_DIRECTORY_NAME)
    if(NOT _suite)
        set(_suite "phosphor-works")
    endif()

    if(PHOSPHOR_PLACEMENT_ENGINE_PLUGIN_INSTALL_DIR)
        set(_destination "${PHOSPHOR_PLACEMENT_ENGINE_PLUGIN_INSTALL_DIR}")
    elseif(PHOSPHOR_EMBED_APP)
        set(_destination "${_phosphor_embed_libdir}/plugins/placement-engine")
    else()
        if(DEFINED KDE_INSTALL_QTPLUGINDIR AND NOT KDE_INSTALL_QTPLUGINDIR STREQUAL "")
            set(_plugindir "${KDE_INSTALL_QTPLUGINDIR}")
        elseif(DEFINED QT6_INSTALL_PLUGINS AND NOT QT6_INSTALL_PLUGINS STREQUAL "")
            set(_plugindir "${QT6_INSTALL_PLUGINS}")
        else()
            message(FATAL_ERROR
                "phosphor_install_placement_mode_plugin(${target}): neither KDE_INSTALL_QTPLUGINDIR nor "
                "QT6_INSTALL_PLUGINS is set. Call find_package(Qt6) first.")
        endif()
        set(_destination "${_plugindir}/${_suite}/placement-engine")
    endif()

    if(PHOSPHOR_EMBED_APP)
        set(_libraries "${_phosphor_embed_libdir}")
    else()
        set(_libraries "${_phosphor_libdir}")
    endif()

    _phosphor_origin_rpath(_rpath "${_destination}" "${_libraries}")
    set_target_properties(${target} PROPERTIES INSTALL_RPATH "${_rpath}")

    if(PHOSPHOR_EMBED_APP)
        phosphor_install_embedded(FOR ${target})
    endif()
    install(TARGETS ${target} LIBRARY DESTINATION "${_destination}")
endfunction()
