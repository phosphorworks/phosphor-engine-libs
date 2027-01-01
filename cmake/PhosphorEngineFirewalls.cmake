# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# The two firewalls of this tree, on phosphor-libs' phosphor_link_firewall.
# If phosphor_link_firewall is not yet defined, this module includes
# PhosphorLinkFirewall.cmake from CMAKE_CURRENT_LIST_DIR first (installed
# package layout), then from PHOSPHOR_LIBS_CMAKE_DIR (in-tree layout). The root
# CMakeLists.txt applies them to the libraries of the tree, and tests/firewalls
# applies them to fixture targets, so the tests check the rules that the tree
# uses.

include_guard(GLOBAL)
if(NOT COMMAND phosphor_link_firewall)
    if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/PhosphorLinkFirewall.cmake")
        include("${CMAKE_CURRENT_LIST_DIR}/PhosphorLinkFirewall.cmake")
    elseif(PHOSPHOR_LIBS_CMAKE_DIR AND EXISTS "${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorLinkFirewall.cmake")
        include("${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorLinkFirewall.cmake")
    endif()
endif()

# _phosphor_engine_unique_firewall_name(<base_name> <out_var>)
#
# Returns <base_name> when no firewall with that name is registered yet.
# Otherwise returns <base_name>-1, <base_name>-2, ... so multiple trees in one
# configure (for example CPM or superbuilds) can each apply the shared helpers.
function(_phosphor_engine_unique_firewall_name base_name out_var)
    get_property(_defined GLOBAL PROPERTY "_PHOSPHOR_LINK_FIREWALL_${base_name}_TARGETS" SET)
    if(NOT _defined)
        set(${out_var} "${base_name}" PARENT_SCOPE)
        return()
    endif()
    set(_idx 1)
    while(TRUE)
        set(_candidate "${base_name}-${_idx}")
        get_property(_defined GLOBAL PROPERTY "_PHOSPHOR_LINK_FIREWALL_${_candidate}_TARGETS" SET)
        if(NOT _defined)
            set(${out_var} "${_candidate}" PARENT_SCOPE)
            return()
        endif()
        math(EXPR _idx "${_idx} + 1")
    endwhile()
endfunction()

# phosphor_engine_qml_firewall(<target>...)
#
# The engine libraries hold authoritative placement, snap and zone state and
# must stay free of the QML/JS engine. The moment one of them links Qt6::Qml or
# Qt6::Quick, the cost model changes: every QObject in the engine gets a JS
# scope, bindings cross language boundaries, and ownership becomes implicit
# through QQmlEngine. That is the trajectory Noctalia could not escape: their
# engines and config were both QML, so multi-day uptime leaks (FD exhaustion,
# GC pauses, JSValue retention across reloads) had nowhere to be fixed without
# a full rewrite.
#
# The walk covers the whole link closure, not the direct links alone: a check
# of the direct lists let PhosphorRegistry's PUBLIC Qt6::Qml reach every
# engine through PhosphorEngine -> PhosphorLayoutApi -> PhosphorRegistry, so
# the engines compiled with QT_QML_LIB while the check reported them clean.
function(phosphor_engine_qml_firewall)
    if(NOT COMMAND phosphor_link_firewall)
        message(FATAL_ERROR "phosphor_engine_qml_firewall: PhosphorLinkFirewall.cmake could not be found. "
                            "Include PhosphorLinkFirewall.cmake, install it beside PhosphorEngineFirewalls.cmake, "
                            "or set PHOSPHOR_LIBS_CMAKE_DIR.")
    endif()
    _phosphor_engine_unique_firewall_name("engine-qml" _fw_name)
    phosphor_link_firewall(${_fw_name}
        TARGETS ${ARGN}
        FORBID "^Qt6?::(Qml|Quick)(Private)?$"
        REASON "Engine libraries must stay free of the QML engine (cmake/PhosphorEngineFirewalls.cmake gives \
the reason). Drop the Qml or Quick edge from the library that carries it, or move the engine's dependency off \
that library."
    )
endfunction()

# phosphor_placement_module_firewall(<target>...)
#
# A settings module plugin can be loaded by any settings host of the suite,
# so it and the libraries that it builds on are built from libraries only.
# Their link closure reaches no target of the app that adds this tree, and
# they compile with no include directory of that app. An app passes what is
# its own through the module's context at run time.
function(phosphor_placement_module_firewall)
    if(NOT COMMAND phosphor_link_firewall)
        message(FATAL_ERROR "phosphor_placement_module_firewall: PhosphorLinkFirewall.cmake could not be found. "
                            "Include PhosphorLinkFirewall.cmake, install it beside PhosphorEngineFirewalls.cmake, "
                            "or set PHOSPHOR_LIBS_CMAKE_DIR.")
    endif()
    _phosphor_engine_unique_firewall_name("placement-module" _fw_name)
    phosphor_link_firewall(${_fw_name}
        TARGETS ${ARGN}
        NO_APP
        REASON "A settings module plugin and the libraries that it builds on must not depend on an app \
(cmake/PhosphorEngineFirewalls.cmake)."
    )
endfunction()
