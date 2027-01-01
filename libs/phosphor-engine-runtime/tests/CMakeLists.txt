# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later

find_package(Qt6 REQUIRED COMPONENTS Test)

if(NOT TARGET PhosphorScrollEngine::PhosphorScrollEngine)
    find_package(PhosphorScrollEngine CONFIG REQUIRED)
endif()

# Shared test isolation: a private D-Bus session (so a test that touches D-Bus
# cannot activate the INSTALLED daemon, which then holds the test's stdout pipe
# open and hangs ctest after the test itself passed) plus a per-target XDG
# sandbox (so nothing writes into the developer's real ~/.config).
# The module lives in phosphor-libs, which this tree adds first and which
# names its cmake/ directory in PHOSPHOR_LIBS_CMAKE_DIR. The guard covers a
# standalone configure of this library directory, where nothing has set it.
if(PHOSPHOR_LIBS_CMAKE_DIR AND EXISTS "${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake")
    include(${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake)
else()
    # Stand-ins so the call sites below need no guard of their own.
    # phosphor_append_test_environment is reproduced EXACTLY, because it is
    # self-contained and because callers use it for things like
    # QT_QPA_PLATFORM=offscreen that the tests need to pass at all. A no-op
    # there would break them rather than merely un-isolate them. The isolation
    # helper degrades to nothing: its private D-Bus session and XDG sandbox need
    # module-level state that does not exist without the module.
    function(phosphor_apply_test_isolation _target)
    endfunction()
    function(phosphor_apply_command_test_isolation)
    endfunction()
    function(phosphor_append_test_environment _test_name)
        set_property(TEST ${_test_name} APPEND PROPERTY ENVIRONMENT ${ARGN})
    endfunction()
endif()
function(phosphorengineruntime_add_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name}
        PRIVATE
            PhosphorEngineRuntime::PhosphorEngineRuntime
            Qt6::Core
            Qt6::Gui
            Qt6::Test
    )
    add_test(NAME ${name} COMMAND ${name})
    phosphor_apply_test_isolation(${name})
    set_property(TEST ${name} APPEND PROPERTY LABELS "phosphorengineruntime")
    # The settings model reads the palette for its theme-following colors, so
    # the tests that read it run a QGuiApplication on the offscreen platform.
    phosphor_append_test_environment(${name} "QT_QPA_PLATFORM=offscreen")
endfunction()

# For a program that needs much time: its test functions run as <parts> tests beside each other, <name>_1 to
# <name>_<parts>. The program uses PARTED_TEST_MAIN, which gives each function to one part. Take so many parts that each
# one needs less than a quarter of its time limit on a CI machine.
#
#   phosphorengineruntime_add_parted_test(<name> <parts> [ENVIRONMENT <variable>=<value>...])
function(phosphorengineruntime_add_parted_test name parts)
    cmake_parse_arguments(PARSE_ARGV 2 arg "" "" "ENVIRONMENT")
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name}
        PRIVATE
            PhosphorEngineRuntime::PhosphorEngineRuntime
            Qt6::Core
            Qt6::Gui
            Qt6::Test
    )
    foreach(part RANGE 1 ${parts})
        set(test ${name}_${part})
        add_test(NAME ${test} COMMAND ${name} --part ${part}/${parts})
        # The first call gives the program its private bus. The second one gives each part folders of its own.
        phosphor_apply_test_isolation(${name} ${test})
        phosphor_apply_command_test_isolation(${test})
        set_property(TEST ${test} APPEND PROPERTY LABELS "phosphorengineruntime")
        phosphor_append_test_environment(${test} "QT_QPA_PLATFORM=offscreen" ${arg_ENVIRONMENT})
    endforeach()
endfunction()

phosphorengineruntime_add_test(test_settings_model)
target_link_libraries(test_settings_model PRIVATE PhosphorEngineRules::PhosphorEngineRules PhosphorRules::PhosphorRules
                      PhosphorZones::PhosphorZones)
phosphorengineruntime_add_test(test_settings_facades)
target_link_libraries(test_settings_facades PRIVATE PhosphorConfig::PhosphorConfig PhosphorLayoutApi::PhosphorLayoutApi
                      PhosphorPaths::PhosphorPaths)
phosphorengineruntime_add_test(test_settings_mistakes)
phosphorengineruntime_add_test(test_trigger_list_setters)
# The table is not a part of the interface of the library.
phosphorengineruntime_add_test(test_setting_keys)
target_sources(test_setting_keys PRIVATE ../src/runtime/services/settingsservice/settingkeys.cpp)
target_include_directories(test_setting_keys PRIVATE ../src)
target_link_libraries(test_setting_keys PRIVATE PhosphorConfig::PhosphorConfig PhosphorPaths::PhosphorPaths
                      PhosphorProtocol::PhosphorProtocol)
phosphorengineruntime_add_test(test_settings_without_gui)
phosphorengineruntime_add_test(test_core_helpers)
phosphorengineruntime_add_test(test_config_backends)
phosphorengineruntime_add_test(test_drag_activation)
phosphorengineruntime_add_test(test_own_workspace_decisions)
phosphorengineruntime_add_test(test_decoration_surfaces)
phosphorengineruntime_add_test(test_desktop_rule_remap)
phosphorengineruntime_add_test(test_layout_picker_renumber)
phosphorengineruntime_add_test(test_workspace_reap_rules)
phosphorengineruntime_add_test(test_screen_rename)
phosphorengineruntime_add_test(test_screen_reshape_tracker)
phosphorengineruntime_add_test(test_screen_rename_release)
phosphorengineruntime_add_test(test_compositor_screens)
target_link_libraries(test_compositor_screens PRIVATE PhosphorEngineRules::PhosphorEngineRules PhosphorRules::PhosphorRules)
phosphorengineruntime_add_parted_test(test_config_autoreload 6)
target_link_libraries(test_config_autoreload PRIVATE PhosphorEngineRules::PhosphorEngineRules
                                                     PhosphorFsLoader::PhosphorFsLoader
                                                     PhosphorProtocol::PhosphorProtocol PhosphorRules::PhosphorRules
                                                     PhosphorZones::PhosphorZones)
phosphorengineruntime_add_test(test_engine_placement_transport)
target_link_libraries(test_engine_placement_transport PRIVATE PhosphorEngineRules::PhosphorEngineRules PhosphorRules::PhosphorRules)
target_compile_definitions(test_engine_placement_transport
    PRIVATE "PHOSPHOR_ENGINE_DATA_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../../../data\"")
phosphorengineruntime_add_test(test_engine_policy)
target_link_libraries(test_engine_policy PRIVATE PhosphorEngineRules::PhosphorEngineRules PhosphorRules::PhosphorRules
                                                 PhosphorSnapEngine::PhosphorSnapEngine PhosphorZones::PhosphorZones)
target_compile_definitions(test_engine_policy
    PRIVATE "PHOSPHOR_ENGINE_DATA_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../../../data\"")
# A screen with the name of a connector and no other data. The screen of the plain offscreen platform has no name.
phosphorengineruntime_add_parted_test(test_desktop_id_moves 12
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen:configfile=${CMAKE_CURRENT_SOURCE_DIR}/connector-screen.json")
target_link_libraries(test_desktop_id_moves PRIVATE PhosphorEngineRules::PhosphorEngineRules PhosphorRules::PhosphorRules
                                                    PhosphorScrollEngine::PhosphorScrollEngine
                                                    PhosphorSnapEngine::PhosphorSnapEngine)
target_compile_definitions(test_desktop_id_moves
    PRIVATE "PHOSPHOR_ENGINE_DATA_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../../../data\"")
phosphorengineruntime_add_parted_test(test_overflow_move 5
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen:configfile=${CMAKE_CURRENT_SOURCE_DIR}/connector-screen.json")
target_link_libraries(test_overflow_move PRIVATE PhosphorEngineRules::PhosphorEngineRules PhosphorRules::PhosphorRules
                                                 PhosphorScrollEngine::PhosphorScrollEngine
                                                 PhosphorSnapEngine::PhosphorSnapEngine
                                                 PhosphorTileEngine::PhosphorTileEngine PhosphorTiles::PhosphorTiles
                                                 PhosphorZones::PhosphorZones)
target_compile_definitions(test_overflow_move
    PRIVATE "PHOSPHOR_ENGINE_DATA_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../../../data\"")
phosphorengineruntime_add_test(test_tiled_count_context)
target_link_libraries(test_tiled_count_context
    PRIVATE PhosphorEngineRules::PhosphorEngineRules PhosphorRules::PhosphorRules PhosphorZones::PhosphorZones)
target_compile_definitions(test_tiled_count_context
    PRIVATE "PHOSPHOR_ENGINE_DATA_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../../../data\"")
phosphorengineruntime_add_test(test_placement_modes)
target_link_libraries(test_placement_modes
    PRIVATE
        PhosphorContextResolver::PhosphorContextResolver
        PhosphorEngine::PhosphorEngine
        PhosphorEngineRules::PhosphorEngineRules
        PhosphorLayer::PhosphorLayer
        PhosphorLayoutApi::PhosphorLayoutApi
        PhosphorPaths::PhosphorPaths
        PhosphorPlacement::PhosphorPlacement
        PhosphorProtocol::Types
        PhosphorRules::PhosphorRules
        PhosphorScreens::PhosphorScreens
        PhosphorScrollEngine::PhosphorScrollEngine
        PhosphorShortcuts::PhosphorShortcuts
        PhosphorSnapEngine::PhosphorSnapEngine
        PhosphorTileEngine::PhosphorTileEngine
        PhosphorWorkspaces::PhosphorWorkspaces
        PhosphorZones::PhosphorZones
)
target_compile_definitions(test_placement_modes
    PRIVATE "PHOSPHOR_ENGINE_DATA_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../../../data\"")
phosphorengineruntime_add_test(test_conversion_elsewhere)
target_link_libraries(test_conversion_elsewhere PRIVATE PhosphorEngineRules::PhosphorEngineRules
                                                        PhosphorRules::PhosphorRules PhosphorZones::PhosphorZones)
phosphorengineruntime_add_test(test_interactive_resize)
target_link_libraries(test_interactive_resize PRIVATE PhosphorTiles::PhosphorTiles PhosphorTileEngine::PhosphorTileEngine
                                                      PhosphorScrollEngine::PhosphorScrollEngine)
target_compile_definitions(test_interactive_resize
    PRIVATE "PHOSPHOR_ENGINE_DATA_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../../../data\"")
phosphorengineruntime_add_test(test_known_desktops_save)
target_link_libraries(test_known_desktops_save PRIVATE PhosphorPlacement::PhosphorPlacement PhosphorRules::PhosphorRules
                                                       PhosphorZones::PhosphorZones)
phosphorengineruntime_add_test(test_layout_service_scrolling)
target_link_libraries(test_layout_service_scrolling PRIVATE PhosphorEngineRules::PhosphorEngineRules
                                                            PhosphorPaths::PhosphorPaths PhosphorRules::PhosphorRules
                                                            PhosphorZones::PhosphorZones)
phosphorengineruntime_add_test(test_shortcut_names)
target_link_libraries(test_shortcut_names PRIVATE PhosphorPaths::PhosphorPaths PhosphorShortcuts::PhosphorShortcuts)
phosphorengineruntime_add_test(test_strip_zones)
phosphorengineruntime_add_test(test_offscreen_overlay)
target_link_libraries(test_offscreen_overlay PRIVATE Qt6::Quick Qt6::Qml)
if(TARGET PhosphorAnimationQmlplugin)
    target_link_libraries(test_offscreen_overlay PRIVATE PhosphorAnimationQmlplugin)
endif()
if(TARGET PhosphorSurfaceQuickQmlplugin)
    target_link_libraries(test_offscreen_overlay PRIVATE PhosphorSurfaceQuickQmlplugin)
endif()
if(TARGET PhosphorZoneRenderingQmlplugin)
    target_link_libraries(test_offscreen_overlay PRIVATE PhosphorZoneRenderingQmlplugin)
endif()
if(TARGET PhosphorDesignQmlplugin)
    target_link_libraries(test_offscreen_overlay PRIVATE PhosphorDesignQmlplugin)
endif()
if(TARGET PhosphorComponentsQmlplugin)
    target_link_libraries(test_offscreen_overlay PRIVATE PhosphorComponentsQmlplugin)
endif()
phosphor_append_test_environment(test_offscreen_overlay "QSG_RHI_BACKEND=null")

phosphorengineruntime_add_test(test_overlay_shared_device)
target_link_libraries(test_overlay_shared_device
    PRIVATE
        PhosphorAnimation::PhosphorAnimation
        PhosphorLayer::PhosphorLayer
        PhosphorProtocol::Types
        PhosphorScreens::PhosphorScreens
        PhosphorSurfaces::PhosphorSurfaces
        Qt6::Qml
        Qt6::Quick
)
if(TARGET PhosphorAnimationQmlplugin)
    target_link_libraries(test_overlay_shared_device PRIVATE PhosphorAnimationQmlplugin)
endif()
if(TARGET PhosphorSurfaceQuickQmlplugin)
    target_link_libraries(test_overlay_shared_device PRIVATE PhosphorSurfaceQuickQmlplugin)
endif()
if(TARGET PhosphorZoneRenderingQmlplugin)
    target_link_libraries(test_overlay_shared_device PRIVATE PhosphorZoneRenderingQmlplugin)
endif()
if(TARGET PhosphorDesignQmlplugin)
    target_link_libraries(test_overlay_shared_device PRIVATE PhosphorDesignQmlplugin)
endif()
if(TARGET PhosphorComponentsQmlplugin)
    target_link_libraries(test_overlay_shared_device PRIVATE PhosphorComponentsQmlplugin)
endif()
phosphor_append_test_environment(test_overlay_shared_device "QSG_RHI_BACKEND=null")

# The bundled data in data/ at this tree's root: every layout and scrolling
# template against its schema and parser, every algorithm through the loader.
phosphorengineruntime_add_test(test_bundled_data)
target_link_libraries(test_bundled_data PRIVATE PhosphorFsLoader::PhosphorFsLoader PhosphorTiles::PhosphorTiles
                                                PhosphorZones::PhosphorZones)
target_compile_definitions(test_bundled_data
    PRIVATE "PHOSPHOR_ENGINE_DATA_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../../../data\"")

# The golden test of the rule vocabulary: a rules file written before the
# vocabulary moved, and what that tree resolved from it.
phosphorengineruntime_add_test(test_rules_golden)
target_link_libraries(test_rules_golden PRIVATE PhosphorRules::PhosphorRules)
target_compile_definitions(test_rules_golden
    PRIVATE "PHOSPHOR_RULES_GOLDEN_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/data/rules-golden\"")

phosphorengineruntime_add_test(test_gestures_settings)
target_link_libraries(test_gestures_settings
    PRIVATE
        PhosphorCompositor::PhosphorCompositor
        PhosphorConfig::PhosphorConfig
        PhosphorEngine::PhosphorEngine
        PhosphorLayer::PhosphorLayer
        PhosphorPaths::PhosphorPaths
        PhosphorProtocol::PhosphorProtocol
        PhosphorScreens::PhosphorScreens
        PhosphorScrollEngine::PhosphorScrollEngine
)

phosphorengineruntime_add_test(test_engineruntime_dod)
target_link_libraries(test_engineruntime_dod
    PRIVATE
        PhosphorAnimation::PhosphorAnimation
        PhosphorEngine::PhosphorEngine
        PhosphorEngineRules::PhosphorEngineRules
        PhosphorLayer::PhosphorLayer
        PhosphorLayoutApi::PhosphorLayoutApi
        PhosphorPaths::PhosphorPaths
        PhosphorRules::PhosphorRules
        PhosphorScreens::PhosphorScreens
        PhosphorZones::PhosphorZones
        Qt6::Quick
)

phosphorengineruntime_add_test(test_engineruntime_benchmark)
target_link_libraries(test_engineruntime_benchmark
    PRIVATE
        PhosphorAnimation::PhosphorAnimation
        PhosphorEngine::PhosphorEngine
        PhosphorEngineRules::PhosphorEngineRules
        PhosphorLayer::PhosphorLayer
        PhosphorLayoutApi::PhosphorLayoutApi
        PhosphorPaths::PhosphorPaths
        PhosphorRules::PhosphorRules
        PhosphorScreens::PhosphorScreens
        PhosphorZones::PhosphorZones
        Qt6::Quick
)
set_property(TEST test_engineruntime_benchmark APPEND PROPERTY LABELS "benchmark")

if(TARGET PhosphorScrollModePlugin)
    foreach(_scroll_plugin_test IN ITEMS
        test_config_autoreload
        test_engine_placement_transport
        test_engine_policy
        test_tiled_count_context)
        target_compile_definitions(${_scroll_plugin_test}
            PRIVATE "PHOSPHOR_CORE_MODE_PLUGIN_DIR=\"$<TARGET_FILE_DIR:PhosphorScrollModePlugin>\"")
        add_dependencies(${_scroll_plugin_test}
            PhosphorSnapModePlugin
            PhosphorAutotileModePlugin
            PhosphorScrollModePlugin)
    endforeach()
endif()

# Each text of the overlays sets a weight of the type scale. The check belongs
# to the source tree of phosphor-components, beside the scale. A build of this
# library alone does not have that tree.
if(TARGET PhosphorDesignQml)
    get_target_property(_engineruntime_design_dir PhosphorDesignQml SOURCE_DIR)
    include("${_engineruntime_design_dir}/tests/TextWeightTest.cmake")
    phosphor_add_text_weight_test(phosphor_engine_runtime_text_weight ${CMAKE_CURRENT_SOURCE_DIR}/../qml)
endif()
