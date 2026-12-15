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
    # QT_QPA_PLATFORM=offscreen that the tests need to pass at all — a no-op
    # there would break them rather than merely un-isolate them. The isolation
    # helper degrades to nothing: its private D-Bus session and XDG sandbox need
    # module-level state that does not exist without the module.
    function(phosphor_apply_test_isolation _target)
    endfunction()
    function(phosphor_append_test_environment _test_name)
        set_property(TEST ${_test_name} APPEND PROPERTY ENVIRONMENT ${ARGN})
    endfunction()
endif()
function(phosphorzonerendering_add_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name}
        PRIVATE
            PhosphorZoneRendering::PhosphorZoneRendering
            Qt6::Core
            Qt6::Gui
            Qt6::Test
    )
    add_test(NAME ${name} COMMAND ${name})
    phosphor_apply_test_isolation(${name})
    set_property(TEST ${name} APPEND PROPERTY LABELS "phosphorzonerendering")
    phosphor_append_test_environment(${name} "QT_QPA_PLATFORM=offscreen")
endfunction()

phosphorzonerendering_add_test(test_zone_entry_scaffold)

# The QML module: both types resolve from the import and instantiate.
phosphorzonerendering_add_test(test_zone_rendering_qml_module)
target_link_libraries(test_zone_rendering_qml_module
    PRIVATE
        PhosphorZoneRendering::PhosphorZoneRenderingQml
        PhosphorZoneRenderingQmlplugin
        Qt6::Qml
        Qt6::Quick
)

# The trusted overlay roots follow the app's overlay pack directory.
phosphorzonerendering_add_test(test_overlay_pack_location)

phosphorzonerendering_add_test(test_zoneshaderitem_dod)
target_link_libraries(test_zoneshaderitem_dod PRIVATE Qt6::Quick PhosphorZones::PhosphorZones)

phosphorzonerendering_add_test(test_phosphorzonerendering_benchmark)
target_link_libraries(test_phosphorzonerendering_benchmark PRIVATE Qt6::Quick)
set_property(TEST test_phosphorzonerendering_benchmark APPEND PROPERTY LABELS "benchmark")
