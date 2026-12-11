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
    placementservicewatcher.cpp
    placementservicewatcher.h
    placementsettingsmodule.cpp
    placementsettingsmodule.h
)

target_link_libraries(PhosphorPlacementSettingsModule
    PRIVATE
        PhosphorPlacementSettings
        PhosphorPlacementSettingsplugin
        PhosphorControl::PhosphorControl
        PhosphorWorkspaces::PhosphorWorkspaces
        Qt6::Core
        Qt6::DBus
        Qt6::Gui
)

set_target_properties(PhosphorPlacementSettingsModule PROPERTIES
    PREFIX ""
    OUTPUT_NAME placement
    AUTOMOC ON
)

# The metadata: the pages, their tree and the static search entries. The
# function generates the module_metadata.json that Q_PLUGIN_METADATA embeds.
# The library has no translation catalogs, so the names are not translated
# here.
phosphor_add_control_module_metadata(PhosphorPlacementSettingsModule
    METADATA ${CMAKE_CURRENT_SOURCE_DIR}/placement-module.json)

# Installs the plugin under the `control` seam and writes the ABI stamp,
# without which the plugin catalog refuses it.
phosphor_install_seam_plugin(PhosphorPlacementSettingsModule SEAM control)
