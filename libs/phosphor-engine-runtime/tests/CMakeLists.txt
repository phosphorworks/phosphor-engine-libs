# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later

find_package(Qt6 REQUIRED COMPONENTS Test)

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

phosphorengineruntime_add_test(test_settings_model)
phosphorengineruntime_add_test(test_trigger_list_setters)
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
phosphorengineruntime_add_test(test_screen_rename_release)
phosphorengineruntime_add_test(test_compositor_screens)
target_link_libraries(test_compositor_screens PRIVATE PhosphorEngineRules::PhosphorEngineRules PhosphorRules::PhosphorRules)
phosphorengineruntime_add_test(test_engine_placement_transport)
target_link_libraries(test_engine_placement_transport PRIVATE PhosphorEngineRules::PhosphorEngineRules PhosphorRules::PhosphorRules)
target_compile_definitions(test_engine_placement_transport
    PRIVATE "PHOSPHOR_ENGINE_DATA_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../../../data\"")
phosphorengineruntime_add_test(test_engine_policy)
target_link_libraries(test_engine_policy PRIVATE PhosphorEngineRules::PhosphorEngineRules PhosphorRules::PhosphorRules
                                                 PhosphorSnapEngine::PhosphorSnapEngine PhosphorZones::PhosphorZones)
target_compile_definitions(test_engine_policy
    PRIVATE "PHOSPHOR_ENGINE_DATA_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../../../data\"")
phosphorengineruntime_add_test(test_desktop_id_moves)
target_link_libraries(test_desktop_id_moves PRIVATE PhosphorEngineRules::PhosphorEngineRules PhosphorRules::PhosphorRules
                                                    PhosphorSnapEngine::PhosphorSnapEngine)
phosphorengineruntime_add_test(test_overflow_move)
target_link_libraries(test_overflow_move PRIVATE PhosphorEngineRules::PhosphorEngineRules PhosphorRules::PhosphorRules
                                                 PhosphorSnapEngine::PhosphorSnapEngine
                                                 PhosphorTileEngine::PhosphorTileEngine PhosphorTiles::PhosphorTiles
                                                 PhosphorZones::PhosphorZones)
target_compile_definitions(test_overflow_move
    PRIVATE "PHOSPHOR_ENGINE_DATA_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../../../data\"")
phosphorengineruntime_add_test(test_tiled_count_context)
target_link_libraries(test_tiled_count_context
    PRIVATE PhosphorEngineRules::PhosphorEngineRules PhosphorRules::PhosphorRules PhosphorTileEngine::PhosphorTileEngine
            PhosphorZones::PhosphorZones)
target_compile_definitions(test_tiled_count_context
    PRIVATE "PHOSPHOR_ENGINE_DATA_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../../../data\"")
phosphorengineruntime_add_test(test_outside_rule_edit)
target_link_libraries(test_outside_rule_edit
    PRIVATE PhosphorEngineRules::PhosphorEngineRules PhosphorPlacement::PhosphorPlacement PhosphorRules::PhosphorRules
            PhosphorZones::PhosphorZones)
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
if(DEFINED phosphor-components_SOURCE_DIR
   AND EXISTS "${phosphor-components_SOURCE_DIR}/libs/phosphor-components/qml/Phosphor/Components")
    set(_per_components_qml_dir "${phosphor-components_SOURCE_DIR}/libs/phosphor-components/qml/Phosphor/Components")
    file(GLOB _per_components_qml CONFIGURE_DEPENDS "${_per_components_qml_dir}/*.qml")
    foreach(_qml IN LISTS _per_components_qml)
        get_filename_component(_qml_basename "${_qml}" NAME)
        set_source_files_properties("${_qml}" PROPERTIES QT_RESOURCE_ALIAS "${_qml_basename}")
        file(STRINGS "${_qml}" _singleton_pragma REGEX "^pragma Singleton[ \t\r]*(//.*)?$")
        if(_singleton_pragma)
            set_source_files_properties("${_qml}" PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
        endif()
    endforeach()
    qt_add_qml_module(phosphor_engine_runtime_test_components
        URI Phosphor.Components
        VERSION 1.0
        STATIC
        QML_FILES ${_per_components_qml}
        OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/test-qml/Phosphor/Components
    )
    target_link_libraries(phosphor_engine_runtime_test_components PUBLIC Qt6::Qml Qt6::Quick)
    target_link_libraries(test_offscreen_overlay PRIVATE phosphor_engine_runtime_test_componentsplugin)
endif()
phosphor_append_test_environment(test_offscreen_overlay "QSG_RHI_BACKEND=null")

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
        PhosphorScrollEngine::PhosphorScrollEngine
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
        PhosphorScrollEngine::PhosphorScrollEngine
        PhosphorZones::PhosphorZones
        Qt6::Quick
)
set_property(TEST test_engineruntime_benchmark APPEND PROPERTY LABELS "benchmark")
