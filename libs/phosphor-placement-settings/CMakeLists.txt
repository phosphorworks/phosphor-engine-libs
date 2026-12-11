# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# PhosphorPlacementSettings holds the code of the placement settings control
# module of phosphor-control.
#
# The library holds the stores of profiles, shader sets and animation presets,
# the services that act on algorithms and shader packs, the shader preview,
# the value labels and the small utilities that they share. It is a static
# library with position-independent code, so that a module plugin can link it.
# Only the tests of this directory link it now. Nothing installs it.
#
# The module depends on libraries only. What is specific to the host (its
# config directory, its own settings keys and its config history) comes at
# run time, from the registrations that the host makes: the app directory of
# PhosphorPaths, and SettingsSchema.h and ConfigMigrationHost.h of the engine
# runtime. The placement module firewall in the root CMakeLists.txt checks the
# link closure.
# Built only as a subdirectory of phosphor-engine-libs.

set(phosphorplacementsettings_SRCS
    src/placementi18n.h
    src/placementsettingsnamespace.h
    src/config/settingsvaluelabels.h
    src/config/settingsvaluelabels.cpp
    # The stores: settings profiles (CRUD, inheritance, the diff and the
    # revert), the shader sets of the three shader domains and the bridge to
    # their presets, and the animation preset library.
    src/stores/animationpresetlibrary.h
    src/stores/animationpresetlibrary.cpp
    src/stores/profilestore.h
    src/stores/profilestore.cpp
    src/stores/profilestore_diff.cpp
    src/stores/profilestore_revert.cpp
    src/stores/shaderpresetbridge.h
    src/stores/shaderpresetbridge.cpp
    src/stores/shadersetstore.h
    src/stores/shadersetstore.cpp
    # The services: Luau algorithm scaffolds and copies, shader pack installs,
    # the motion-set domain of the animation sets, and the connection of every
    # edit signal of Settings to a sink.
    src/services/algorithmscaffold.h
    src/services/algorithmscaffold.cpp
    src/services/algorithmservice.h
    src/services/algorithmservice.cpp
    src/services/motionsetdomain.h
    src/services/motionsetdomain.cpp
    src/services/settingsedits.h
    src/services/settingsedits.cpp
    src/services/shaderpackinstaller.h
    src/services/shaderpackinstaller.cpp
    # The live preview of a zone shader, and its feed from a shader registry.
    src/shaderpreview/ishaderpreviewbackend.h
    src/shaderpreview/shaderpreviewcontroller.h
    src/shaderpreview/shaderpreviewcontroller.cpp
    src/utils/registryshaderpreviewbackend.h
    # Small helpers that several pages share.
    src/utils/animationfileutils.h
    src/utils/animationfileutils.cpp
    src/utils/dbusutils.h
    src/utils/modifierutils.h
    src/utils/modifierutils.cpp
    src/utils/screenhelper.h
    src/utils/screenhelper.cpp
    src/utils/screenprovider.h
    src/utils/screenprovider.cpp
    src/utils/triggerutils.h
    src/utils/triggerutils.cpp
    src/utils/virtualscreenutils.h
    src/utils/virtualscreenutils.cpp
)

find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Core DBus Gui Quick)

# The phosphor-libs packages: targets of the same build under CPM, else
# installed packages (the Nix build).
if(NOT TARGET PhosphorAnimation::PhosphorAnimation)
    find_package(PhosphorAnimation CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorAudio::PhosphorAudio)
    find_package(PhosphorAudio CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorIdentity::PhosphorIdentity)
    find_package(PhosphorIdentity CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorProtocol::PhosphorProtocol)
    find_package(PhosphorProtocol CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorRules::PhosphorRules)
    find_package(PhosphorRules CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorScreens::PhosphorScreens)
    find_package(PhosphorScreens CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorShaders::PhosphorShaders)
    find_package(PhosphorShaders CONFIG REQUIRED)
endif()

add_library(PhosphorPlacementSettings STATIC ${phosphorplacementsettings_SRCS})

set_target_properties(PhosphorPlacementSettings PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_include_directories(PhosphorPlacementSettings PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_compile_features(PhosphorPlacementSettings PUBLIC cxx_std_20)

target_link_libraries(PhosphorPlacementSettings
    PUBLIC
        Qt6::Core
        Qt6::DBus
        Qt6::Gui
        Qt6::Quick
        PhosphorAnimation::PhosphorAnimation
        PhosphorAudio::PhosphorAudio
        PhosphorEngineRuntime::PhosphorEngineRuntime
        PhosphorIdentity::PhosphorIdentity
        PhosphorProtocol::PhosphorProtocol
        PhosphorRules::PhosphorRules
        PhosphorScreens::PhosphorScreens
        PhosphorShaders::PhosphorShaders
        PhosphorTiles::PhosphorTiles
        PhosphorZoneRendering::PhosphorZoneRendering
        PhosphorZones::PhosphorZones
)

if(PHOSPHOR_ENGINE_LIBS_TESTS)
    add_subdirectory(tests)
endif()
