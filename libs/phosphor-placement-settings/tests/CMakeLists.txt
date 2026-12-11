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

# The test host, in every test executable. An OBJECT library, so its static
# initializer is always linked in.
add_library(phosphor_placement_settings_test_host OBJECT helpers/TestHost.cpp helpers/TestHost.h)
target_include_directories(phosphor_placement_settings_test_host PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(phosphor_placement_settings_test_host
    PUBLIC
        Qt6::Core
        PhosphorConfig::PhosphorConfig
        PhosphorEngineRules::PhosphorEngineRules
        PhosphorEngineRuntime::PhosphorEngineRuntime
        PhosphorPaths::PhosphorPaths
        PhosphorRules::PhosphorRules
)

# phosphor_placement_settings_add_test(<source>)
#
# One test from <source> (a path under this directory), named after its file.
function(phosphor_placement_settings_add_test _source)
    get_filename_component(_name ${_source} NAME_WE)
    add_executable(${_name} ${_source})
    target_link_libraries(${_name}
        PRIVATE
            PhosphorPlacementSettings
            phosphor_placement_settings_test_host
            Qt6::Core
            Qt6::Gui
            Qt6::Test
    )
    add_test(NAME ${_name} COMMAND ${_name})
    set_property(TEST ${_name} APPEND PROPERTY LABELS "phosphorplacementsettings")
endfunction()

phosphor_placement_settings_add_test(config/test_settingsvaluelabels.cpp)
phosphor_placement_settings_add_test(services/test_algorithm_blank_scaffold.cpp)
phosphor_placement_settings_add_test(services/test_algorithm_copy_suffix.cpp)
# The scaffold test loads each bundled algorithm of this repository's data/.
phosphor_placement_settings_add_test(services/test_algorithm_scaffold.cpp)
target_compile_definitions(test_algorithm_scaffold PRIVATE "P_ENGINE_DATA_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/../../../data\"")
phosphor_placement_settings_add_test(services/test_algorithm_scaffold_rejects.cpp)
phosphor_placement_settings_add_test(services/test_settings_edits.cpp)
phosphor_placement_settings_add_test(stores/test_profilestore.cpp)
phosphor_placement_settings_add_test(stores/test_shaderpresetbridge.cpp)
phosphor_placement_settings_add_test(utils/test_modifier_utils.cpp)

# Every test above runs with a private D-Bus session, XDG tree and HOME.
phosphor_apply_directory_test_isolation()
