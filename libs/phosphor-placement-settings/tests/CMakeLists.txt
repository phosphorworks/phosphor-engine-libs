# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# The tests of the placement settings module. Each test links the test host
# (helpers/TestHost.cpp), which installs a settings host before main, as a host
# program does at the top of its own main(). Each test but a MODULE test also
# links the library.

find_package(Qt6 REQUIRED COMPONENTS Quick QuickControls2 Test)

include(${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake)

if(NOT TARGET PhosphorConfig::PhosphorConfig)
    find_package(PhosphorConfig CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorPaths::PhosphorPaths)
    find_package(PhosphorPaths CONFIG REQUIRED)
endif()
# The shader items of the pages (org.phosphor.surface): a target of the same
# build under CPM, else the installed package, whose config adds the plugin.
if(NOT TARGET PhosphorSurfaceQuickQmlplugin)
    find_package(PhosphorSurfaceQuick CONFIG REQUIRED)
endif()

set(_phosphor_placement_settings_test_host_links
    Qt6::Core
    PhosphorConfig::PhosphorConfig
    PhosphorEngineRules::PhosphorEngineRules
    PhosphorEngineRuntime::PhosphorEngineRuntime
    PhosphorPaths::PhosphorPaths
    PhosphorRules::PhosphorRules
)

# The test host, in every test executable. An OBJECT library, so its static
# initializer is always linked in.
add_library(phosphor_placement_settings_test_host OBJECT helpers/TestHost.cpp helpers/TestHost.h)
target_include_directories(phosphor_placement_settings_test_host PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(phosphor_placement_settings_test_host PUBLIC ${_phosphor_placement_settings_test_host_links})

# The same host without dynamic workspaces, for the tests that check the
# module for such a host.
add_library(phosphor_placement_settings_test_host_no_workspaces OBJECT helpers/TestHost.cpp helpers/TestHost.h)
target_compile_definitions(phosphor_placement_settings_test_host_no_workspaces
    PUBLIC PLACEMENT_TEST_HOST_NO_WORKSPACES)
target_include_directories(phosphor_placement_settings_test_host_no_workspaces PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(phosphor_placement_settings_test_host_no_workspaces
    PUBLIC ${_phosphor_placement_settings_test_host_links})

# The tests that load the module plugin copy it here first, not under /tmp,
# which may be mounted noexec. A test process that crashes leaves its staged
# directories here.
# `rm -rf <build>/libs/phosphor-placement-settings/tests/module-staging`
# removes them.
set(PHOSPHOR_PLACEMENT_SETTINGS_MODULE_STAGING_DIR ${CMAKE_CURRENT_BINARY_DIR}/module-staging)
file(MAKE_DIRECTORY ${PHOSPHOR_PLACEMENT_SETTINGS_MODULE_STAGING_DIR})

# phosphor_placement_settings_add_test(<source> [NAME <name>] [NO_WORKSPACES] [QML] [MODULE])
#
# One test from <source> (a path under this directory), named after its file
# or <name>. NO_WORKSPACES links the host without dynamic workspaces. QML
# links the QML module of the pages and the phosphor-control and
# phosphor-animation QML plugins, and runs the test on the offscreen platform.
# MODULE builds the module plugin first, adds the harness that loads it into
# a ModuleHost (helpers/ModuleHarness.cpp) and ModuleTestHost, and runs the
# test on the offscreen platform. Such a test links no copy of the library,
# since the plugin has its own, so it reads the objects of the plugin through
# their properties.
# Every test gets the bundled algorithms of this repository, the pinned
# surface and animation shader packs, and the paths of the module
# (P_MODULE_DIR, its qml/ and src/ directories).
function(phosphor_placement_settings_add_test _source)
    cmake_parse_arguments(_arg "NO_WORKSPACES;QML;MODULE" "NAME" "" ${ARGN})
    get_filename_component(_name ${_source} NAME_WE)
    if(_arg_NAME)
        set(_name ${_arg_NAME})
    endif()
    set(_host phosphor_placement_settings_test_host)
    if(_arg_NO_WORKSPACES)
        set(_host phosphor_placement_settings_test_host_no_workspaces)
    endif()
    add_executable(${_name} ${_source})
    target_link_libraries(${_name}
        PRIVATE
            ${_host}
            Qt6::Core
            Qt6::Gui
            Qt6::Test
    )
    # A test that loads the plugin links no copy of the library: the plugin
    # has its own, and two copies register the QML types twice.
    if(NOT _arg_MODULE)
        target_link_libraries(${_name} PRIVATE PhosphorPlacementSettings)
    endif()
    if(_arg_QML)
        target_link_libraries(${_name}
            PRIVATE
                PhosphorPlacementSettingsplugin
                PhosphorControl::PhosphorControlQml
                PhosphorControlQmlplugin
                PhosphorAnimationQmlplugin
                Qt6::Quick
                Qt6::QuickControls2
        )
    endif()
    # qmlsource.h, the reader of the module sources.
    target_include_directories(${_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(${_name} PRIVATE
        "P_MODULE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/..\""
        "P_MODULE_QML_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../qml\""
        "P_MODULE_SRC_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../src\""
        "P_TEST_COMPONENTS_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/components\""
        "P_TEST_QML_DATA_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/qml/data\""
        "P_ENGINE_DATA_DIR=\"${PROJECT_SOURCE_DIR}/data\""
        "PHOSPHOR_SURFACE_PACKS_DIR=\"${PHOSPHOR_SURFACE_PACKS_DIR}\""
        "PHOSPHOR_ANIMATION_PACKS_DIR=\"${PHOSPHOR_ANIMATION_PACKS_DIR}\""
        "P_MODULE_METADATA=\"${CMAKE_CURRENT_SOURCE_DIR}/../module/placement-module.json\"")
    if(_arg_MODULE)
        target_sources(${_name} PRIVATE helpers/ModuleHarness.cpp helpers/ModuleHarness.h)
        target_link_libraries(${_name}
            PRIVATE
                PhosphorControl::PhosphorControl
                PhosphorControl::PhosphorControlTest
                Qt6::Qml
        )
        add_dependencies(${_name} PhosphorPlacementSettingsModule)
        target_compile_definitions(${_name} PRIVATE
            "P_MODULE_PLUGIN=\"$<TARGET_FILE:PhosphorPlacementSettingsModule>\""
            "P_MODULE_STAGING_DIR=\"${PHOSPHOR_PLACEMENT_SETTINGS_MODULE_STAGING_DIR}\"")
    endif()
    add_test(NAME ${_name} COMMAND ${_name})
    if(_arg_QML OR _arg_MODULE)
        phosphor_append_test_environment(${_name} "QT_QPA_PLATFORM=offscreen")
    endif()
    set_property(TEST ${_name} APPEND PROPERTY LABELS "phosphorplacementsettings")
endfunction()

phosphor_placement_settings_add_test(appstate/test_app_state.cpp)
phosphor_placement_settings_add_test(appstate/test_settings_transfer.cpp)
phosphor_placement_settings_add_test(components/test_accessible_expansion.cpp QML)
phosphor_placement_settings_add_test(components/test_combo_popup_delegates.cpp QML)
phosphor_placement_settings_add_test(components/test_layout_card_focus.cpp QML)
phosphor_placement_settings_add_test(components/test_menu_order.cpp QML)
phosphor_placement_settings_add_test(components/test_preset_row.cpp QML)
phosphor_placement_settings_add_test(components/test_rule_row_width.cpp QML)
phosphor_placement_settings_add_test(components/test_shortcut_capture_field.cpp QML)
phosphor_placement_settings_add_test(config/test_settingsvaluelabels.cpp)
phosphor_placement_settings_add_test(module/test_placement_module.cpp MODULE)
phosphor_placement_settings_add_test(module/test_placement_module_chrome.cpp MODULE)
# The metadata carries the translations of the fixture catalog only when this
# repository's own build chose it (see the CMakeLists.txt of the library).
if(PHOSPHOR_PLACEMENT_SETTINGS_MODULE_TS_FIXTURE)
    phosphor_placement_settings_add_test(module/test_placement_module_localized.cpp MODULE)
endif()
phosphor_placement_settings_add_test(module/test_placement_module_metadata.cpp)
phosphor_placement_settings_add_test(module/test_placement_module_pages.cpp MODULE)
phosphor_placement_settings_add_test(module/test_placement_module_testhost.cpp MODULE)
phosphor_placement_settings_add_test(pages/test_algorithm_tuning.cpp)
phosphor_placement_settings_add_test(pages/test_animation_controller_pages.cpp)
phosphor_placement_settings_add_test(pages/test_animation_page_scope.cpp)
phosphor_placement_settings_add_test(pages/test_animation_preview_controller.cpp)
phosphor_placement_settings_add_test(pages/test_animations_general_config_page.cpp)
phosphor_placement_settings_add_test(pages/test_animations_group_write_bounds.cpp)
phosphor_placement_settings_add_test(pages/test_animations_group_writes.cpp)
phosphor_placement_settings_add_test(pages/test_animations_motion_sets.cpp)
phosphor_placement_settings_add_test(pages/test_animations_page_controller.cpp)
phosphor_placement_settings_add_test(pages/test_animations_presets.cpp)
phosphor_placement_settings_add_test(pages/test_animations_qml_contracts.cpp)
phosphor_placement_settings_add_test(pages/test_animations_profile_store_sync.cpp)
phosphor_placement_settings_add_test(pages/test_animations_shader_overrides.cpp)
phosphor_placement_settings_add_test(pages/test_animations_shader_param_writes.cpp)
phosphor_placement_settings_add_test(pages/test_animations_stale_params.cpp)
phosphor_placement_settings_add_test(pages/test_animations_suppression_mirror.cpp)
phosphor_placement_settings_add_test(pages/test_config_page_session.cpp)
phosphor_placement_settings_add_test(pages/test_decoration_page_scope.cpp)
phosphor_placement_settings_add_test(pages/test_decoration_surface_pages.cpp)
phosphor_placement_settings_add_test(pages/test_decorationpagecontroller.cpp)
phosphor_placement_settings_add_test(pages/test_decorationpreviewcontroller.cpp)
phosphor_placement_settings_add_test(pages/test_editor_config_page.cpp)
phosphor_placement_settings_add_test(pages/test_general_config_page.cpp)
phosphor_placement_settings_add_test(pages/test_gestures_page.cpp)
phosphor_placement_settings_add_test(pages/test_layout_library_parts.cpp)
phosphor_placement_settings_add_test(pages/test_overlays_appearance_config_page.cpp)
phosphor_placement_settings_add_test(pages/test_overlays_page_controller.cpp)
phosphor_placement_settings_add_test(pages/test_overlays_qml_contracts.cpp)
phosphor_placement_settings_add_test(pages/test_overlays_sets.cpp)
phosphor_placement_settings_add_test(pages/test_overview_config_page.cpp)
phosphor_placement_settings_add_test(pages/test_placement_order.cpp)
phosphor_placement_settings_add_test(pages/test_pointer_qml_contracts.cpp)
phosphor_placement_settings_add_test(pages/test_profiles_page_staging.cpp)
phosphor_placement_settings_add_test(pages/test_rules_page_parts.cpp)
phosphor_placement_settings_add_test(pages/test_scrolling_columns_config_page.cpp)
phosphor_placement_settings_add_test(pages/test_scrolling_tabs_config_page.cpp)
phosphor_placement_settings_add_test(pages/test_scrolling_triggers.cpp)
phosphor_placement_settings_add_test(pages/test_scrolling_window_config_pages.cpp)
phosphor_placement_settings_add_test(pages/test_settings_catalog.cpp)
phosphor_placement_settings_add_test(pages/test_shader_domain_config_pages.cpp)
phosphor_placement_settings_add_test(pages/test_snapping_behavior_config_pages.cpp)
phosphor_placement_settings_add_test(pages/test_snapping_triggers.cpp)
phosphor_placement_settings_add_test(pages/test_tiling_algorithm_config_page.cpp)
phosphor_placement_settings_add_test(pages/test_tiling_window_config_pages.cpp)
phosphor_placement_settings_add_test(pages/test_virtual_screens_config_page.cpp)
phosphor_placement_settings_add_test(pages/test_window_appearance_config_page.cpp)
phosphor_placement_settings_add_test(pages/test_workspaces_config_pages.cpp)
phosphor_placement_settings_add_test(pages/test_zone_selector_config_pages.cpp)
phosphor_placement_settings_add_test(qml/test_placement_context.cpp QML)
phosphor_placement_settings_add_test(qml/test_placement_qml_i18n.cpp)
phosphor_placement_settings_add_test(qml/test_placement_qml_module.cpp QML)
phosphor_placement_settings_add_test(qml/test_placement_qml_pages_load.cpp QML)
# The pages also import the shader items, the zone items and Phosphor.Components,
# which a host supplies. The test builds Phosphor.Components as a static module
# from the pinned phosphor-components archive, so that every page compiles.
# The module has no qmldir, so the test takes every QML file of its directory.
# A file with a "pragma Singleton" line is a singleton.
set(_phosphor_components_qml_dir "${phosphor-components_SOURCE_DIR}/libs/phosphor-components/qml/Phosphor/Components")
file(GLOB _phosphor_components_qml CONFIGURE_DEPENDS "${_phosphor_components_qml_dir}/*.qml")
if(NOT _phosphor_components_qml)
    message(FATAL_ERROR "The phosphor-components archive has no QML file in ${_phosphor_components_qml_dir}")
endif()
foreach(_qml IN LISTS _phosphor_components_qml)
    get_filename_component(_qml_basename "${_qml}" NAME)
    set_source_files_properties("${_qml}" PROPERTIES QT_RESOURCE_ALIAS "${_qml_basename}")
    file(STRINGS "${_qml}" _singleton_pragma REGEX "^pragma Singleton[ \t\r]*(//.*)?$")
    if(_singleton_pragma)
        set_source_files_properties("${_qml}" PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
    endif()
endforeach()
qt_add_qml_module(phosphor_placement_settings_test_components
    URI Phosphor.Components
    VERSION 1.0
    STATIC
    QML_FILES ${_phosphor_components_qml}
    OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/test-qml/Phosphor/Components
)
target_link_libraries(phosphor_placement_settings_test_components PUBLIC Qt6::Qml Qt6::Quick)
target_link_libraries(test_placement_qml_pages_load
    PRIVATE
        PhosphorSurfaceQuickQmlplugin
        PhosphorZoneRenderingQmlplugin
        phosphor_placement_settings_test_componentsplugin
)
# The singleton PlacementContext gives its settings to the zone colors of
# Phosphor.Components, which a host supplies, and warns without them.
target_link_libraries(test_placement_context PRIVATE phosphor_placement_settings_test_componentsplugin)
target_link_libraries(test_placement_qml_module PRIVATE phosphor_placement_settings_test_componentsplugin)
target_link_libraries(test_placement_module PRIVATE phosphor_placement_settings_test_componentsplugin)
# The layout card shows a thumbnail, which uses the zone items and Phosphor.Components.
target_link_libraries(test_layout_card_focus
    PRIVATE
        PhosphorSurfaceQuickQmlplugin
        PhosphorZoneRenderingQmlplugin
        phosphor_placement_settings_test_componentsplugin
)
phosphor_placement_settings_add_test(rules/test_rule_controller.cpp)
phosphor_placement_settings_add_test(rules/test_rule_controller_overview.cpp)
phosphor_placement_settings_add_test(rules/test_rule_controller_vocabulary.cpp)
phosphor_placement_settings_add_test(rules/test_rule_lookups.cpp)
phosphor_placement_settings_add_test(rules/test_rule_model.cpp)
phosphor_placement_settings_add_test(rules/test_rule_picker_options.cpp)
phosphor_placement_settings_add_test(search/test_search_providers.cpp)
phosphor_placement_settings_add_test(services/test_algorithm_blank_scaffold.cpp)
phosphor_placement_settings_add_test(services/test_algorithm_copy_suffix.cpp)
phosphor_placement_settings_add_test(services/test_algorithm_scaffold.cpp)
phosphor_placement_settings_add_test(services/test_algorithm_scaffold_rejects.cpp)
phosphor_placement_settings_add_test(services/test_layout_store.cpp)
phosphor_placement_settings_add_test(services/test_page_registry.cpp)
phosphor_placement_settings_add_test(services/test_settings_edits.cpp)
phosphor_placement_settings_add_test(services/test_settings_session.cpp)
phosphor_placement_settings_add_test(stores/test_decoration_sets.cpp)
phosphor_placement_settings_add_test(stores/test_decoration_sets_validation.cpp)
phosphor_placement_settings_add_test(stores/test_profilestore.cpp)
phosphor_placement_settings_add_test(stores/test_shaderpresetbridge.cpp)
phosphor_placement_settings_add_test(test_page_owned_config_keys.cpp)
phosphor_placement_settings_add_test(test_placement_settings_dod.cpp)
phosphor_placement_settings_add_test(test_placement_settings_benchmark.cpp)
set_property(TEST test_placement_settings_benchmark APPEND PROPERTY LABELS "benchmark")
phosphor_placement_settings_add_test(test_screen_states_cache.cpp)
phosphor_placement_settings_add_test(utils/test_modifier_utils.cpp)
# The same checks against a host without dynamic workspaces.
phosphor_placement_settings_add_test(test_page_owned_config_keys.cpp NAME test_page_owned_config_keys_no_workspaces
    NO_WORKSPACES)
phosphor_placement_settings_add_test(rules/test_rule_controller_vocabulary.cpp
    NAME test_rule_controller_vocabulary_no_workspaces NO_WORKSPACES)
phosphor_placement_settings_add_test(pages/test_workspaces_config_pages.cpp
    NAME test_workspaces_config_pages_no_workspaces NO_WORKSPACES)
phosphor_placement_settings_add_test(module/test_placement_module.cpp NAME test_placement_module_no_workspaces
    NO_WORKSPACES MODULE)
target_link_libraries(test_placement_module_no_workspaces PRIVATE phosphor_placement_settings_test_componentsplugin)
phosphor_placement_settings_add_test(module/test_placement_module_testhost.cpp
    NAME test_placement_module_testhost_no_workspaces NO_WORKSPACES MODULE)

# Every test above runs with a private D-Bus session, XDG tree and HOME.
phosphor_apply_directory_test_isolation()

# The menu scenarios wait up to 120 s for their last step, the default limit
# of a test, and then report the steps that failed. Give them the time to
# report.
set_tests_properties(test_menu_order PROPERTIES TIMEOUT 240)
