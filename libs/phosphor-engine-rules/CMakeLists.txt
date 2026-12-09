# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# PhosphorEngineRules — the rule action vocabulary and the match fields of the
# placement engines and of a compositor that hosts them.
#
# phosphor-rules ships no action vocabulary. This library holds the wire
# strings, param keys, bounds, token sets and slot ids of the placement,
# context and appearance actions, the descriptors that validate them, the
# evaluator scopes, the placement match fields (MatchFields.h), and the
# helpers built on them (ContextRuleBridge,
# ExclusionRules, ruleHasLiveEffectAction). A process registers the
# descriptors at its composition root (Registration.h).
#
# Dependency surface: Qt6::Core and PhosphorRules only. It needs nothing else
# of this tree, so a program that writes rules for a placement host can add
# this directory alone.

cmake_minimum_required(VERSION 3.16)

set(PHOSPHORENGINERULES_VERSION "0.2.0")

# The Qt floor this library requires AND advertises in its generated
# PhosphorEngineRulesConfig.cmake. Taken from the top-level QT_MIN_VERSION when
# built in-tree so the two cannot drift, with its own value for a STANDALONE
# build, where that variable does not exist.
if(DEFINED QT_MIN_VERSION)
    set(PHOSPHORENGINERULES_QT_MIN ${QT_MIN_VERSION})
else()
    set(PHOSPHORENGINERULES_QT_MIN "6.11.0")
endif()

if(NOT PROJECT_VERSION)
    project(PhosphorEngineRules VERSION ${PHOSPHORENGINERULES_VERSION} LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_AUTOMOC ON)
endif()

include(GenerateExportHeader)

# ═══════════════════════════════════════════════════════════════════════════════
# Dependencies
# ═══════════════════════════════════════════════════════════════════════════════

find_package(Qt6 ${PHOSPHORENGINERULES_QT_MIN} REQUIRED COMPONENTS Core)

if(NOT TARGET PhosphorRules::PhosphorRules)
    find_package(PhosphorRules 0.3.0 CONFIG REQUIRED)
endif()

# ═══════════════════════════════════════════════════════════════════════════════
# Library
# ═══════════════════════════════════════════════════════════════════════════════

set(phosphorenginerules_public_HDRS
    include/PhosphorEngineRules/PhosphorEngineRules.h
    include/PhosphorEngineRules/ActionTypes.h
    include/PhosphorEngineRules/ActionParams.h
    include/PhosphorEngineRules/ActionSlots.h
    include/PhosphorEngineRules/Tags.h
    include/PhosphorEngineRules/Registration.h
    include/PhosphorEngineRules/MatchFields.h
    include/PhosphorEngineRules/ContextRuleBridge.h
    include/PhosphorEngineRules/ExclusionRules.h
    include/PhosphorEngineRules/LiveEffect.h
)

set(phosphorenginerules_SRCS
    src/descriptors_p.h
    src/descriptors_engine.cpp
    src/descriptors_appearance.cpp
    src/descriptors_indicators.cpp
    src/registration.cpp
    src/matchfields.cpp
    src/exclusionrules.cpp
    src/liveeffect.cpp
)

if(NOT COMMAND phosphor_install_targets)
    # Configured on its own: the install functions come with phosphor-libs.
    find_package(PhosphorPaths REQUIRED)
endif()
add_library(PhosphorEngineRules SHARED
    ${phosphorenginerules_public_HDRS}
    ${phosphorenginerules_SRCS}
)

add_library(PhosphorEngineRules::PhosphorEngineRules ALIAS PhosphorEngineRules)

generate_export_header(PhosphorEngineRules
    EXPORT_FILE_NAME ${CMAKE_CURRENT_BINARY_DIR}/phosphorenginerules_export.h
    EXPORT_MACRO_NAME PHOSPHORENGINERULES_EXPORT
)

if(NOT DEFINED KDE_INSTALL_INCLUDEDIR)
    include(GNUInstallDirs)
    set(KDE_INSTALL_INCLUDEDIR ${CMAKE_INSTALL_INCLUDEDIR})
endif()

target_include_directories(PhosphorEngineRules
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}>
        $<INSTALL_INTERFACE:${KDE_INSTALL_INCLUDEDIR}>
)

target_compile_features(PhosphorEngineRules PUBLIC cxx_std_20)

target_link_libraries(PhosphorEngineRules
    PUBLIC
        Qt6::Core
        # RuleAction, ActionRegistry, Rule and RuleSet surface in the API.
        PhosphorRules::PhosphorRules
)

set_target_properties(PhosphorEngineRules PROPERTIES
    VERSION ${PHOSPHORENGINERULES_VERSION}
    SOVERSION 0
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)

# ═══════════════════════════════════════════════════════════════════════════════
# Tests
# ═══════════════════════════════════════════════════════════════════════════════

if(CMAKE_PROJECT_NAME STREQUAL "PhosphorEngineRules" OR PHOSPHOR_ENGINE_LIBS_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# ═══════════════════════════════════════════════════════════════════════════════
# Install
# ═══════════════════════════════════════════════════════════════════════════════

if(NOT DEFINED KDE_INSTALL_LIBDIR)
    include(GNUInstallDirs)
    set(KDE_INSTALL_LIBDIR ${CMAKE_INSTALL_LIBDIR})
endif()
if(NOT DEFINED KDE_INSTALL_BINDIR)
    include(GNUInstallDirs)
    set(KDE_INSTALL_BINDIR ${CMAKE_INSTALL_BINDIR})
endif()

phosphor_install_targets(TARGETS PhosphorEngineRules EXPORT PhosphorEngineRulesTargets)

phosphor_install_devel(EXPORT PhosphorEngineRulesTargets
    FILE PhosphorEngineRulesTargets.cmake
    NAMESPACE PhosphorEngineRules::
    DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/PhosphorEngineRules
)

include(CMakePackageConfigHelpers)
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/PhosphorEngineRulesConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorEngineRulesConfig.cmake"
    INSTALL_DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/PhosphorEngineRules
)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorEngineRulesConfigVersion.cmake"
    VERSION ${PHOSPHORENGINERULES_VERSION}
    COMPATIBILITY SameMajorVersion
)
phosphor_install_devel(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorEngineRulesConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/PhosphorEngineRulesConfigVersion.cmake"
    DESTINATION ${KDE_INSTALL_LIBDIR}/cmake/PhosphorEngineRules
)

phosphor_install_devel(DIRECTORY include/PhosphorEngineRules/
    DESTINATION ${KDE_INSTALL_INCLUDEDIR}/PhosphorEngineRules
    FILES_MATCHING PATTERN "*.h"
)

phosphor_install_devel(FILES ${CMAKE_CURRENT_BINARY_DIR}/phosphorenginerules_export.h
    DESTINATION ${KDE_INSTALL_INCLUDEDIR}/PhosphorEngineRules
)
