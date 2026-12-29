# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later

if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../../../cmake/PhosphorPlacementModePlugin.cmake")
    include("${CMAKE_CURRENT_LIST_DIR}/../../../cmake/PhosphorPlacementModePlugin.cmake")
endif()

add_library(PhosphorAutotileModePlugin MODULE
    autotilemodepluginmodule.h
    autotilemodepluginmodule.cpp
)

target_link_libraries(PhosphorAutotileModePlugin
    PRIVATE
        PhosphorTileEngine::PhosphorTileEngine
        PhosphorEngine::PhosphorEngine
        Qt6::Core
)

if(COMMAND phosphor_install_placement_mode_plugin)
    phosphor_install_placement_mode_plugin(PhosphorAutotileModePlugin OUTPUT_NAME autotile)
endif()
