# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# The tests of the placement settings module. Each test links the library and
# the test host (helpers/TestHost.cpp), which installs a settings host before
# main, as a host program does at the top of its own main().

find_package(Qt6 REQUIRED COMPONENTS Test)

include(${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake)

if(NOT TARGET PhosphorConfig::PhosphorConfig)
    find_package(PhosphorConfig CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorPaths::PhosphorPaths)
    find_package(PhosphorPaths CONFIG REQUIRED)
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

# phosphor_placement_settings_add_test(<source> [NAME <name>] [NO_WORKSPACES])
#
# One test from <source> (a path under this directory), named after its file
# or <name>. NO_WORKSPACES links the host without dynamic workspaces. Every
# test gets the bundled algorithms of this repository and the pinned surface
# and animation shader packs.
function(phosphor_placement_settings_add_test _source)
    cmake_parse_arguments(_arg "NO_WORKSPACES" "NAME" "" ${ARGN})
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
            PhosphorPlacementSettings
            ${_host}
            Qt6::Core
            Qt6::Gui
            Qt6::Test
    )
    target_compile_definitions(${_name} PRIVATE
        "P_ENGINE_DATA_DIR=\"${PROJECT_SOURCE_DIR}/data\""
        "PHOSPHOR_SURFACE_PACKS_DIR=\"${PHOSPHOR_SURFACE_PACKS_DIR}\""
        "PHOSPHOR_ANIMATION_PACKS_DIR=\"${PHOSPHOR_ANIMATION_PACKS_DIR}\"")
    add_test(NAME ${_name} COMMAND ${_name})
    set_property(TEST ${_name} APPEND PROPERTY LABELS "phosphorplacementsettings")
endfunction()

phosphor_placement_settings_add_test(config/test_settingsvaluelabels.cpp)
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
phosphor_placement_settings_add_test(pages/test_animations_profile_store_sync.cpp)
phosphor_placement_settings_add_test(pages/test_animations_shader_overrides.cpp)
phosphor_placement_settings_add_test(pages/test_animations_shader_param_writes.cpp)
phosphor_placement_settings_add_test(pages/test_animations_stale_params.cpp)
phosphor_placement_settings_add_test(pages/test_animations_suppression_mirror.cpp)
phosphor_placement_settings_add_test(pages/test_decoration_page_scope.cpp)
phosphor_placement_settings_add_test(pages/test_decoration_surface_pages.cpp)
phosphor_placement_settings_add_test(pages/test_decorationpagecontroller.cpp)
phosphor_placement_settings_add_test(pages/test_decorationpreviewcontroller.cpp)
phosphor_placement_settings_add_test(pages/test_editor_config_page.cpp)
phosphor_placement_settings_add_test(pages/test_general_config_page.cpp)
phosphor_placement_settings_add_test(pages/test_layout_library_parts.cpp)
phosphor_placement_settings_add_test(pages/test_overlays_appearance_config_page.cpp)
phosphor_placement_settings_add_test(pages/test_overlays_page_controller.cpp)
phosphor_placement_settings_add_test(pages/test_overlays_sets.cpp)
phosphor_placement_settings_add_test(pages/test_overview_config_page.cpp)
phosphor_placement_settings_add_test(pages/test_placement_order.cpp)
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
phosphor_placement_settings_add_test(rules/test_rule_controller.cpp)
phosphor_placement_settings_add_test(rules/test_rule_controller_overview.cpp)
phosphor_placement_settings_add_test(rules/test_rule_controller_vocabulary.cpp)
phosphor_placement_settings_add_test(rules/test_rule_lookups.cpp)
phosphor_placement_settings_add_test(rules/test_rule_model.cpp)
phosphor_placement_settings_add_test(rules/test_rule_picker_options.cpp)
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
phosphor_placement_settings_add_test(test_screen_states_cache.cpp)
phosphor_placement_settings_add_test(utils/test_modifier_utils.cpp)
# The same checks against a host without dynamic workspaces.
phosphor_placement_settings_add_test(test_page_owned_config_keys.cpp NAME test_page_owned_config_keys_no_workspaces
    NO_WORKSPACES)
phosphor_placement_settings_add_test(rules/test_rule_controller_vocabulary.cpp
    NAME test_rule_controller_vocabulary_no_workspaces NO_WORKSPACES)
phosphor_placement_settings_add_test(pages/test_workspaces_config_pages.cpp
    NAME test_workspaces_config_pages_no_workspaces NO_WORKSPACES)

# Every test above runs with a private D-Bus session, XDG tree and HOME.
phosphor_apply_directory_test_isolation()
