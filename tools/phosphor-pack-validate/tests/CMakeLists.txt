# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# The tests of phosphor-pack-validate. Each builds deliberately broken packs in
# a temporary directory on top of a family's shared contract and asserts the
# diagnostic, so a lint that is deleted fails a test. The shared contracts and
# the real pack trees come from the phosphor-shader-packs commit
# cmake/PhosphorEngineLibsDependencies.cmake pins, as PHOSPHOR_<FAMILY>_PACKS_DIR.
# Whether the packs themselves are clean is checked in phosphor-shader-packs.
#
#   test_pack_validators:          pack, parameter, token and buffer lints of the
#                                  animation and overlay families
#   test_pack_validator_presets:   the preset lints of those families
#   test_pointer_pack_validator:   the same for the pointer family
#   test_surface_pack_validator:   the same for the surface family
#   test_surface_pack_lints:       the surface metadata lints the file above does
#                                  not reach, one negative slot each
#   test_surface_blur_chain_lints: the lints of the builtin blur family
#   test_animation_pack_bakes:     the animation stage bakes on both hosts, and
#                                  the multipass buffer passes
#   test_pack_model_detection:     the shared/ marker lookup and include roots
#   test_uniform_block_layout:     the GLSL offsets of the base members of the
#                                  animation and pointer blocks against
#                                  BaseUniforms
#
# Every executable links all four family arms, so a lint deleted from one arm
# breaks no link. A new arm gets its own file here, with a negative slot for
# every lint it adds.
#
# glslang: the animation, surface and pointer arms compile the compositor's
# stages through glslangValidator. Their fixtures QSKIP without it, so the
# targets stay runnable on a machine without the tool. Every test here gets the
# pinned glslang on PATH (phosphor_engine_libs_put_glslang_on_test_path).

find_package(Qt6 REQUIRED COMPONENTS Test)
include(${PHOSPHOR_LIBS_CMAKE_DIR}/PhosphorTestIsolation.cmake)

foreach(_pv_test IN ITEMS test_pack_validators test_pack_validator_presets test_pointer_pack_validator
                          test_surface_pack_validator test_surface_pack_lints test_surface_blur_chain_lints
                          test_animation_pack_bakes test_pack_model_detection test_uniform_block_layout)
    add_executable(${_pv_test} ${_pv_test}.cpp packvalidatortesthelpers.h xdgenvguard.h)
    target_link_libraries(${_pv_test} PRIVATE Qt6::Test phosphor_pack_validators)
    target_compile_definitions(${_pv_test} PRIVATE
        "PHOSPHOR_SURFACE_PACKS_DIR=\"${PHOSPHOR_SURFACE_PACKS_DIR}\""
        "PHOSPHOR_ANIMATION_PACKS_DIR=\"${PHOSPHOR_ANIMATION_PACKS_DIR}\""
        "PHOSPHOR_OVERLAY_PACKS_DIR=\"${PHOSPHOR_OVERLAY_PACKS_DIR}\""
        "PHOSPHOR_POINTER_PACKS_DIR=\"${PHOSPHOR_POINTER_PACKS_DIR}\"")
    add_test(NAME ${_pv_test} COMMAND ${_pv_test})
    phosphor_apply_test_isolation(${_pv_test})
    set_property(TEST ${_pv_test} APPEND PROPERTY LABELS "phosphorpackvalidate")
    # These suites spawn glslangValidator for each negative pack fixture and run
    # in parallel under ctest, which can cross the 120 s default on aarch64 CI.
    set_tests_properties(${_pv_test} PROPERTIES TIMEOUT 300)
    # QT_QPA_PLATFORM=offscreen: headless. PHOSPHOR_DISABLE_SHADER_DISK_CACHE:
    # the persistent shader cache keys on the expanded source alone, not on the
    # baker configuration, so a warm cache would answer a stage-compile
    # assertion with an earlier bake.
    phosphor_append_test_environment(${_pv_test} "QT_QPA_PLATFORM=offscreen" "PHOSPHOR_DISABLE_SHADER_DISK_CACHE=1")
    phosphor_engine_libs_put_glslang_on_test_path(${_pv_test})
endforeach()
