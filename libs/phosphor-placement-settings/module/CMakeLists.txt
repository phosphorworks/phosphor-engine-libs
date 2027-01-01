# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# The `placement` control module: a plugin of the `control` seam that a
# phosphor-control ModuleHost loads. It links the static library of this
# directory's parent and its static QML module, so the plugin carries the
# pages, their QML and their types, and the host process links none of them.

# phosphor_install_seam_plugin and phosphor_stamp_seam_plugin.
include("${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorSuite.cmake")

if(NOT TARGET PhosphorWorkspaces::PhosphorWorkspaces)
    find_package(PhosphorWorkspaces CONFIG REQUIRED)
endif()

add_library(PhosphorPlacementSettingsModule MODULE
    placementchrome.cpp
    placementchrome.h
    placementcomposition.cpp
    placementcomposition.h
    placementcomposition_register.cpp
    placementmodulelogging.h
    placementservicewatcher.h
    placementsettingsmodule.cpp
    placementsettingsmodule.h
)

target_link_libraries(PhosphorPlacementSettingsModule
    PRIVATE
        PhosphorPlacementControlCore::PhosphorPlacementControlCore
        PhosphorPlacementSettings
        PhosphorPlacementSettingsplugin
        PhosphorControl::PhosphorControl
        PhosphorWorkspaces::PhosphorWorkspaces
        Qt6::Core
        Qt6::Gui
)

set_target_properties(PhosphorPlacementSettingsModule PROPERTIES
    PREFIX ""
    OUTPUT_NAME placement
    AUTOMOC ON
)

# The metadata: the pages, their tree and the static search entries. The
# function generates the module_metadata.json that Q_PLUGIN_METADATA embeds.
#
# This repository has no translations. A host that builds the plugin gives
# the catalogs that translate the names and the search entries of the
# metadata (context PhosphorControlModule) before it adds this tree:
#
#   PHOSPHOR_PLACEMENT_SETTINGS_MODULE_TS_FILES       the .ts files
#   PHOSPHOR_PLACEMENT_SETTINGS_MODULE_TS_UNFINISHED  ON when the catalogs ship
#                                                     unfinished translations
#
# Without catalogs the names stay in English. The MODULE_STRINGS_FILE property
# of the plugin target names the strings, for the lupdate run of the host.
set(_placement_module_metadata_flags "")
if(PHOSPHOR_PLACEMENT_SETTINGS_MODULE_TS_UNFINISHED)
    set(_placement_module_metadata_flags UNFINISHED)
endif()
phosphor_add_control_module_metadata(PhosphorPlacementSettingsModule
    METADATA ${CMAKE_CURRENT_SOURCE_DIR}/placement-module.json
    VERSION ${PROJECT_VERSION}
    TS_FILES ${PHOSPHOR_PLACEMENT_SETTINGS_MODULE_TS_FILES}
    ${_placement_module_metadata_flags})

# Installs the plugin under the `control` seam and writes the ABI stamp,
# without which the plugin catalog refuses it.
phosphor_install_seam_plugin(PhosphorPlacementSettingsModule SEAM control)
