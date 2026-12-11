# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# PhosphorPlacementSettings holds the code of the placement settings control
# module of phosphor-control.
#
# The library holds the stores of profiles, shader sets and animation presets,
# the services that act on algorithms and shader packs, the page controllers
# and page data, the page registry and topology, the settings session, the
# rule editor, the layout store, the search providers, the shader preview, the
# value labels and the small utilities that they share. It is a static
# library with position-independent code, so that a module plugin can link it.
# Only the tests of this directory link it now. Nothing installs it.
#
# The module depends on libraries only. What is specific to the host (its
# config directory, its own settings keys and its config history) comes at
# run time, from the registrations that the host makes: the app directory of
# PhosphorPaths, and SettingsSchema.h, ConfigMigrationHost.h and
# PlacementSettingsHost.h of the engine runtime. The placement module firewall
# in the root CMakeLists.txt checks the link closure.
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
    # The session of the module: the dirty marks and the values of each page,
    # Reset and Discard, the staging of the pages that write outside the
    # config file, and the edits that come from outside a page.
    src/appstate/isettingssession.h
    src/services/externaleditscope.h
    src/services/externaleditscope.cpp
    src/services/layoutstore.h
    src/services/layoutstore.cpp
    src/pageadapter.h
    src/pageadapter.cpp
    src/services/pageregistry.h
    src/services/pageregistry.cpp
    src/services/settingssession.h
    src/services/settingssession.cpp
    src/services/settingssession_pagereset.cpp
    src/services/settingssession_pagestate.cpp
    src/services/settingsstagingdomain.h
    src/services/settingsstagingdomain.cpp
    src/services/stagingservice.h
    src/services/stagingservice.cpp
    # The page controllers, their data and the parts that several pages share.
    src/pages/algorithmcatalog.cpp
    src/pages/algorithmcatalog.h
    src/pages/algorithmtuning.cpp
    src/pages/algorithmtuning.h
    src/pages/animationconstants.cpp
    src/pages/animationconstants.h
    src/pages/animationpagescope.cpp
    src/pages/animationpagescope.h
    src/pages/animationpreviewcontroller.cpp
    src/pages/animationpreviewcontroller.h
    src/pages/animations_controller_detail.h
    src/pages/animationspagecontroller.cpp
    src/pages/animationspagecontroller.h
    src/pages/animationspagecontroller_groupwrites.cpp
    src/pages/animationspagecontroller_overrides.cpp
    src/pages/animationspagecontroller_paths.cpp
    src/pages/animationspagecontroller_shaders.cpp
    src/pages/choiceoptions.cpp
    src/pages/choiceoptions.h
    src/pages/configpage.cpp
    src/pages/configpage.h
    src/pages/decoration_controller_detail.h
    src/pages/decorationpagecontroller.cpp
    src/pages/decorationpagecontroller.h
    src/pages/decorationpagecontroller_browser.cpp
    src/pages/decorationpagecontroller_paths.cpp
    src/pages/decorationpagecontroller_sets.cpp
    src/pages/decorationpagescope.cpp
    src/pages/decorationpagescope.h
    src/pages/decorationpreviewcontroller.cpp
    src/pages/decorationpreviewcontroller.h
    src/pages/fontstyles.cpp
    src/pages/fontstyles.h
    src/pages/generalpagecontroller.cpp
    src/pages/generalpagecontroller.h
    src/pages/layoutlibrary.cpp
    src/pages/layoutlibrary.h
    src/pages/monitorscope.cpp
    src/pages/monitorscope.h
    src/pages/namedworkspaces.cpp
    src/pages/namedworkspaces.h
    src/pages/overlayspagecontroller.cpp
    src/pages/overlayspagecontroller.h
    src/pages/overlayspagecontroller_sets.cpp
    src/pages/pagedata.cpp
    src/pages/pagedata.h
    src/pages/pagekeys.cpp
    src/pages/pagekeys.h
    src/pages/pagetopology.cpp
    src/pages/pagetopology.h
    src/pages/perscreenoverrides.cpp
    src/pages/perscreenoverrides.h
    src/pages/placementorder.cpp
    src/pages/placementorder.h
    src/pages/pointer_controller_detail.h
    src/pages/pointerpreviewcontroller.cpp
    src/pages/pointerpreviewcontroller.h
    src/pages/profilepagecontroller.cpp
    src/pages/profilepagecontroller.h
    src/pages/quicklayoutslots.cpp
    src/pages/quicklayoutslots.h
    src/pages/runningwindows.cpp
    src/pages/runningwindows.h
    src/pages/screenassignments.cpp
    src/pages/screenassignments.h
    src/pages/screenstatescache.cpp
    src/pages/screenstatescache.h
    src/pages/scrollingconstants.cpp
    src/pages/scrollingconstants.h
    src/pages/scrollingtriggers.cpp
    src/pages/scrollingtriggers.h
    src/pages/settingscatalog.cpp
    src/pages/settingscatalog.h
    src/pages/settingsvaluesource.cpp
    src/pages/settingsvaluesource.h
    src/pages/shortcutrecorder.cpp
    src/pages/shortcutrecorder.h
    src/pages/snappingtriggers.cpp
    src/pages/snappingtriggers.h
    src/pages/tilingtriggers.cpp
    src/pages/tilingtriggers.h
    src/pages/virtualscreenstaging.cpp
    src/pages/virtualscreenstaging.h
    # The window rules: the rule model, its controller and the authoring
    # vocabulary.
    src/rules/matchexpressiontreemodel.cpp
    src/rules/matchexpressiontreemodel.h
    src/rules/ruleauthoring.cpp
    src/rules/ruleauthoring.h
    src/rules/ruleauthoring_actiondescriptions.cpp
    src/rules/ruleauthoring_actionparams.cpp
    src/rules/ruleauthoring_actions.cpp
    src/rules/ruleauthoring_p.h
    src/rules/rulecontroller.cpp
    src/rules/rulecontroller.h
    src/rules/rulecontroller_baseline.cpp
    src/rules/rulecontroller_lookups.cpp
    src/rules/rulecontroller_views.cpp
    src/rules/rulelookups.cpp
    src/rules/rulelookups.h
    src/rules/rulelookups_install.cpp
    src/rules/rulemodel.cpp
    src/rules/rulemodel.h
    src/rules/rulemodel_fieldtables.cpp
    src/rules/rulemodel_labels.cpp
    src/rules/rulemodel_matchlabels.cpp
    src/rules/rulepickeroptions.cpp
    src/rules/rulepickeroptions.h
    src/rules/ruletemplates.cpp
    src/rules/ruletemplates.h
    # The search providers of the module.
    src/search/searchproviders.cpp
    src/search/searchproviders.h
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

find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Core DBus Gui Qml Quick)

# The phosphor-libs packages: targets of the same build under CPM, else
# installed packages (the Nix build).
if(NOT TARGET PhosphorConfig::PhosphorConfig)
    find_package(PhosphorConfig CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorControl::PhosphorControl)
    find_package(PhosphorControl CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorLayoutApi::PhosphorLayoutApi)
    find_package(PhosphorLayoutApi CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorPointer::PhosphorPointer)
    find_package(PhosphorPointer CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorRendering::PhosphorRendering)
    find_package(PhosphorRendering CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorShortcuts::PhosphorShortcuts)
    find_package(PhosphorShortcuts CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorSurface::PhosphorSurface)
    find_package(PhosphorSurface CONFIG REQUIRED)
endif()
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

# GCC 16's LTO pass reports a false -Wmaybe-uninitialized in the staging of
# the decoration sets (stageEntries) when the link re-partitions the
# function. Keep this one file out of LTO, and silence the same false report
# in its own compile.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set_source_files_properties(src/pages/decorationpagecontroller_sets.cpp PROPERTIES
        COMPILE_OPTIONS "-fno-lto;-Wno-maybe-uninitialized")
endif()

target_include_directories(PhosphorPlacementSettings PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_compile_features(PhosphorPlacementSettings PUBLIC cxx_std_20)

target_link_libraries(PhosphorPlacementSettings
    PUBLIC
        Qt6::Core
        Qt6::DBus
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
        PhosphorAnimation::PhosphorAnimation
        PhosphorAudio::PhosphorAudio
        PhosphorConfig::PhosphorConfig
        PhosphorControl::PhosphorControl
        PhosphorEngineRules::PhosphorEngineRules
        PhosphorEngineRuntime::PhosphorEngineRuntime
        PhosphorIdentity::PhosphorIdentity
        PhosphorLayoutApi::PhosphorLayoutApi
        PhosphorPointer::PhosphorPointer
        PhosphorProtocol::PhosphorProtocol
        PhosphorRendering::PhosphorRendering
        PhosphorRules::PhosphorRules
        PhosphorScreens::PhosphorScreens
        PhosphorShaders::PhosphorShaders
        PhosphorShortcuts::PhosphorShortcuts
        PhosphorSurface::PhosphorSurface
        PhosphorTiles::PhosphorTiles
        PhosphorZoneRendering::PhosphorZoneRendering
        PhosphorZones::PhosphorZones
)

if(PHOSPHOR_ENGINE_LIBS_TESTS)
    add_subdirectory(tests)
endif()
