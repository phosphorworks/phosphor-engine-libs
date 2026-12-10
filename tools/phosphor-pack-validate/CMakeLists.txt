# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# phosphor-pack-validate: the offline checker of the shader packs of every
# family (surface, animation, overlay, pointer). It parses metadata.json with
# the parsers the runtimes use, reproduces the runtime GLSL assembly (entry
# scaffold, p_<id> preamble, includes) and bakes every stage through headless
# glslang (QShaderBaker, CPU only, no GPU or Wayland). phosphor-shader-packs
# runs it in CI, and pack authors run it before a commit. It links
# PhosphorZoneRendering for the zone entry scaffold of the overlay family,
# which is why it lives in this repository and not in phosphor-libs.
#
# The validator sources are an object library, so that the tests link the same
# objects the program runs.

# The phosphor-libs packages it links, which the tree declares when it is added
# and an installed phosphor-libs (PHOSPHOR_LIBS_INSTALLED) provides.
foreach(_ppv_package PhosphorPaths PhosphorFsLoader PhosphorRendering PhosphorShaders PhosphorAnimation
                     PhosphorSurface PhosphorPointer)
    if(NOT TARGET ${_ppv_package}::${_ppv_package})
        find_package(${_ppv_package} CONFIG REQUIRED)
    endif()
endforeach()

add_library(phosphor_pack_validators OBJECT
    packvalidator_overlay.cpp
    packvalidator_animation.cpp
    packvalidator_surface.cpp
    packvalidator_surface_lints.cpp
    packvalidator_surface_buffer_lints.cpp
    packvalidator_pointer.cpp
    packvalidatorcommon.cpp
    packvalidator_compositor.cpp
)
target_include_directories(phosphor_pack_validators PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

# The British spellings that the text lints report come from tools/british-spelling.txt.
# workspace/tools/sync writes that file from the one list of the suite, which the
# prose check of an app reads too. Each line that does not start with "#" is one
# alternative of the expression.
set(_ppv_british_file "${CMAKE_CURRENT_SOURCE_DIR}/../british-spelling.txt")
file(STRINGS "${_ppv_british_file}" _ppv_british REGEX "^[^#]")
list(JOIN _ppv_british "|" PPV_BRITISH_SPELLING)
configure_file(britishspelling.h.in "${CMAKE_CURRENT_BINARY_DIR}/britishspelling.h" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_ppv_british_file}")
target_include_directories(phosphor_pack_validators PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(phosphor_pack_validators
    PUBLIC
        PhosphorPaths::PhosphorPaths
        PhosphorFsLoader::PhosphorFsLoader
        PhosphorZoneRendering::PhosphorZoneRendering
        PhosphorRendering::PhosphorRendering
        PhosphorShaders::PhosphorShaders
        PhosphorAnimation::PhosphorAnimation
        PhosphorSurface::PhosphorSurface
        PhosphorPointer::PhosphorPointer
        Qt6::Core
        # PUBLIC: packvalidatorcommon.h, which the tests include, names QShader
        # (rhi/qshader.h), and the validators bake through ShaderCompiler.h
        # (rhi/qshaderbaker.h). Qt ships the rhi/ headers only as private headers.
        Qt6::GuiPrivate
        Qt6::ShaderToolsPrivate
)

add_executable(phosphor-pack-validate main.cpp)
target_link_libraries(phosphor-pack-validate PRIVATE phosphor_pack_validators)

# A developer program: installed with the libraries' developer files. An app
# that embeds this tree and ships the program installs it itself.
phosphor_install_devel(TARGETS phosphor-pack-validate RUNTIME DESTINATION ${KDE_INSTALL_BINDIR})

if(PHOSPHOR_ENGINE_LIBS_TESTS)
    add_subdirectory(tests)
endif()
