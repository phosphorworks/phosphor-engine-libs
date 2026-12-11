# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# The two firewalls of this tree, on phosphor-libs' phosphor_link_firewall
# (PhosphorLinkFirewall.cmake, which the caller includes first). The root
# CMakeLists.txt applies them to the libraries of the tree, and
# tests/firewalls applies them to fixture targets, so the tests check the rules
# that the tree uses.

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
    phosphor_link_firewall(engine-qml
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
    phosphor_link_firewall(placement-module
        TARGETS ${ARGN}
        NO_APP
        REASON "A settings module plugin and the libraries that it builds on must not depend on an app \
(cmake/PhosphorEngineFirewalls.cmake)."
    )
endfunction()
