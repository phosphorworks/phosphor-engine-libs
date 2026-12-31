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
# library with position-independent code, so that the module plugin (module/)
# can link it. The plugin and the tests link it. Nothing installs it.
#
# The module depends on libraries only. What is specific to the host (its
# config directory, its own settings keys and its config history) comes at
# run time, from the registrations that the host makes: the app directory of
# PhosphorPaths, and SettingsSchema.h, ConfigMigrationHost.h and
# PlacementSettingsHost.h of the engine runtime. The placement module firewall
# in the root CMakeLists.txt checks the link closure.
# Built only as a subdirectory of phosphor-engine-libs.

set(phosphorplacementsettings_SRCS
    src/pageids.h
    src/placementi18n.h
    src/placementsettingsnamespace.h
    src/config/jsongrouppath.h
    src/config/jsongrouppath.cpp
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
    # config file, and the edits that come from outside a page. The slices of
    # the state that the pages read (the dirty state, the edit actions, the
    # view and the config file), and the export and import of all settings.
    src/appstate/appstate.h
    src/appstate/appstate.cpp
    src/appstate/isettingssession.h
    src/appstate/settingstransfer.h
    src/appstate/settingstransfer.cpp
    src/services/externaleditscope.h
    src/services/externaleditscope.cpp
    src/services/layoutstore.h
    src/services/layoutstore.cpp
    src/pageadapter.h
    src/pageadapter.cpp
    src/services/pageregistry.h
    src/services/pageregistry.cpp
    src/services/placementhostresolver.h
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
    src/pages/gesturebindingspart.cpp
    src/pages/gesturebindingspart.h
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
    # The C++ types of the QML module: the translation and settings
    # singletons of the pages, the file URL helper, and the shader preview
    # items.
    src/qml/fileurl.h
    src/qml/fileurl.cpp
    src/qml/placementcontext.h
    src/qml/placementcontext.cpp
    src/qml/placementqmli18n.h
    src/qml/placementqmli18n.cpp
    src/qml/shaderpreviewitems.h
    # Small helpers that several pages share.
    src/utils/animationfileutils.h
    src/utils/animationfileutils.cpp
    src/utils/modifierutils.h
    src/utils/modifierutils.cpp
    src/utils/placementipcclient.h
    src/utils/screenhelper.h
    src/utils/screenhelper.cpp
    src/utils/screenprovider.h
    src/utils/screenprovider.cpp
    src/utils/triggerutils.h
    src/utils/triggerutils.cpp
    src/utils/virtualscreenutils.h
    src/utils/virtualscreenutils.cpp
)

find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Core Gui Qml Quick)

# The phosphor-libs packages: targets of the same build under CPM, else
# installed packages (the Nix build).
if(NOT TARGET PhosphorConfig::PhosphorConfig)
    find_package(PhosphorConfig CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorFsLoader::PhosphorFsLoader)
    find_package(PhosphorFsLoader CONFIG REQUIRED)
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
if(NOT TARGET PhosphorIpc::PhosphorIpcCore)
    find_package(PhosphorIpc CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorPlacementIpc::PhosphorPlacementIpc)
    find_package(PhosphorPlacementIpc CONFIG REQUIRED)
endif()
if(NOT TARGET PhosphorProtocol::Types)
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

# The module plugin links the library, its QML plugin and the resource
# objects that qt_add_qml_module adds, so every target of this directory is
# position-independent. A toolchain that does not build PIE by default (Fedora)
# fails the link of the plugin otherwise.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

add_library(PhosphorPlacementSettings STATIC ${phosphorplacementsettings_SRCS})

# GCC 16's LTO pass reports a false -Wmaybe-uninitialized in the staging of
# the decoration sets (stageEntries) when the link re-partitions the
# function. Keep this one file out of LTO, and silence the same false report
# in its own compile.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set_source_files_properties(src/pages/decorationpagecontroller_sets.cpp PROPERTIES
        COMPILE_OPTIONS "-fno-lto;-Wno-maybe-uninitialized")
endif()

target_include_directories(PhosphorPlacementSettings PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_compile_features(PhosphorPlacementSettings PUBLIC cxx_std_23)

target_link_libraries(PhosphorPlacementSettings
    PUBLIC
        Qt6::Core
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
        PhosphorAnimation::PhosphorAnimation
        PhosphorAudio::PhosphorAudio
        PhosphorConfig::PhosphorConfig
        PhosphorControl::PhosphorControl
        # DesktopRemap: the settings catalog maps desktop numbers through a renumber.
        PhosphorEngine::PhosphorEngine
        PhosphorEngineRules::PhosphorEngineRules
        PhosphorEngineRuntime::PhosphorEngineRuntime
        PhosphorFsLoader::PhosphorFsLoader
        PhosphorIdentity::PhosphorIdentity
        PhosphorIpc::PhosphorIpcCore
        PhosphorLayoutApi::PhosphorLayoutApi
        PhosphorPlacementControlCore::PhosphorPlacementControlCore
        PhosphorPlacementIpc::PhosphorPlacementIpc
        PhosphorPointer::PhosphorPointer
        PhosphorProtocol::Types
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

# The QML module of the pages, org.phosphor.placementsettings. Each file is
# served at its path in this directory (qml/<path>) under the module, so a
# page keeps the relative imports of its directory. The pages reach the
# settings and the window through PlacementContext and PlacementWindow, not
# through context properties of the host.
set(phosphorplacementsettings_QML
    qml/EditorPage.qml
    qml/GeneralPage.qml
    qml/OrderingPage.qml
    qml/PlacementWindow.qml
    qml/components/ConfigComboBox.qml
    qml/components/ConfigIntPercentSlider.qml
    qml/components/ConfigModifierComboBox.qml
    qml/components/ConfigPercentSlider.qml
    qml/components/ConfigShortcutField.qml
    qml/components/ConfigSpinBox.qml
    qml/components/ConfigSwitch.qml
    qml/components/ConfigTriggerGraceRow.qml
    qml/components/ExpandableRowDelegate.qml
    qml/components/FileDropZone.qml
    qml/components/FilterMenuButton.qml
    qml/components/GlobalTimingDefaultsCard.qml
    qml/components/GroupSortBar.qml
    qml/components/FindShortcut.qml
    qml/components/FontPreviewSizeRow.qml
    qml/components/HoverTip.qml
    qml/components/InputCapture.qml
    qml/components/MatchValueCombo.qml
    qml/components/MetadataChip.qml
    qml/components/ModifierAndMouseCheckBoxes.qml
    qml/components/ModifierComboBox.qml
    qml/components/SectionHeaderPill.qml
    qml/components/SmallText.qml
    qml/components/StayOpenMenuItem.qml
    qml/components/ThemeFallbackColorControl.qml
    qml/components/ThemeFallbackColorRow.qml
    qml/components/TipIconButton.qml
    qml/components/TriggerCaptureHints.qml
    qml/components/TriggerGraceRow.qml
    qml/components/TriggerLabels.qml
    qml/components/WindowFilterCard.qml
    qml/dialogs/FontPickerDialog.qml
    qml/dialogs/PositionPicker.qml
    qml/dialogs/WindowPickerDialog.qml
    qml/js/AlgorithmCapabilities.js
    qml/js/EasingCurve.js
    qml/js/ExportFileName.js
    qml/js/GroupSortLogic.js
    qml/js/LayoutFilterLogic.js
    qml/js/MatchWireValue.js
    qml/js/MenuInsert.js
    qml/js/PresetList.js
    qml/js/ProfileDiffTree.js
    qml/js/ScreenItems.js
    qml/js/SearchAnchorHelpers.js
    qml/js/SpringPhysics.js
    qml/js/WizardUtils.js
    qml/pages/animations/AnimatedBoxTrack.qml
    qml/pages/animations/AnimationEventCard.qml
    qml/pages/animations/AnimationEventCardBanners.qml
    qml/pages/animations/AnimationEventCardList.qml
    qml/pages/animations/AnimationEventCardShaderIo.qml
    qml/pages/animations/AnimationEventCardTimingIo.qml
    qml/pages/animations/AnimationEventCardWriters.qml
    qml/pages/animations/AnimationProfileEditor.qml
    qml/pages/animations/AnimationWindowFilterCard.qml
    qml/pages/animations/AnimationsDesktopsPage.qml
    qml/pages/animations/AnimationsEditorPage.qml
    qml/pages/animations/AnimationsGeneralPage.qml
    qml/pages/animations/AnimationsMotionSetsPage.qml
    qml/pages/animations/AnimationsOsdsPage.qml
    qml/pages/animations/AnimationsOverlaysPage.qml
    qml/pages/animations/AnimationsPresetsPage.qml
    qml/pages/animations/AnimationsScrollingPage.qml
    qml/pages/animations/AnimationsShadersPage.qml
    qml/pages/animations/AnimationsShellPage.qml
    qml/pages/animations/AnimationsSidePanelsPage.qml
    qml/pages/animations/AnimationsSimplePage.qml
    qml/pages/animations/AnimationsWidgetsPage.qml
    qml/pages/animations/AnimationsWindowDraggingPage.qml
    qml/pages/animations/AnimationsWindowMotionPage.qml
    qml/pages/animations/AnimationsWindowsPage.qml
    qml/pages/animations/CurveEditorDialog.qml
    qml/pages/animations/CurvePresets.qml
    qml/pages/animations/CurveThumbnail.qml
    qml/pages/animations/EasingPreview.qml
    qml/pages/animations/InertAnimationEventChip.qml
    qml/pages/animations/SpringPreview.qml
    qml/pages/animations/StockAnimationConflictChip.qml
    qml/pages/decoration/DecorationOsdsPage.qml
    qml/pages/decoration/DecorationPointerPage.qml
    qml/pages/decoration/DecorationPopupsPage.qml
    qml/pages/decoration/DecorationSetsPage.qml
    qml/pages/decoration/DecorationShadersPage.qml
    qml/pages/decoration/DecorationShellPage.qml
    qml/pages/decoration/DecorationSurfaceCard.qml
    qml/pages/decoration/DecorationSurfaceCardList.qml
    qml/pages/decoration/DecorationWindowsPage.qml
    qml/pages/decoration/OsdCard.qml
    qml/pages/decoration/WindowAppearancePage.qml
    qml/pages/gestures/GesturesPage.qml
    qml/pages/layouts/AspectRatioLabels.qml
    qml/pages/layouts/GapsSettingsCard.qml
    qml/pages/layouts/LayoutBrowserPage.qml
    qml/pages/layouts/LayoutComboBox.qml
    qml/pages/layouts/LayoutContextMenu.qml
    qml/pages/layouts/LayoutFilterBar.qml
    qml/pages/layouts/LayoutGridDelegate.qml
    qml/pages/layouts/LayoutManageCard.qml
    qml/pages/layouts/LayoutMenus.qml
    qml/pages/layouts/LayoutThumbnail.qml
    qml/pages/layouts/NewLayoutDialog.qml
    qml/pages/layouts/QuickLayoutSlotsCard.qml
    qml/pages/overlays/OverlaySetsPage.qml
    qml/pages/overlays/OverlayShaderAssignmentCard.qml
    qml/pages/overlays/OverlaysAppearancePage.qml
    qml/pages/overlays/OverlaysAssignmentsPage.qml
    qml/pages/overlays/OverlaysLibraryPage.qml
    qml/pages/profiles/NewProfileDialog.qml
    qml/pages/profiles/ProfileComboBox.qml
    qml/pages/profiles/ProfileDiffView.qml
    qml/pages/profiles/ProfileRow.qml
    qml/pages/profiles/ProfileSignature.qml
    qml/pages/profiles/ProfileSwitcherHeader.qml
    qml/pages/profiles/ProfilesPage.qml
    qml/pages/rules/ActionListEditor.qml
    qml/pages/rules/ActionListView.qml
    qml/pages/rules/ActionParamEditors.qml
    qml/pages/rules/ActionParamPickers.qml
    qml/pages/rules/ActionPresetEditor.qml
    qml/pages/rules/ActionRow.qml
    qml/pages/rules/ActionShaderParamsEditor.qml
    qml/pages/rules/AddRuleWizard.qml
    qml/pages/rules/MatchExpressionEditor.qml
    qml/pages/rules/MatchExpressionView.qml
    qml/pages/rules/MatchLeafEditor.qml
    qml/pages/rules/RuleEditorBody.qml
    qml/pages/rules/RuleEditorSheet.qml
    qml/pages/rules/RuleEditorStatusBar.qml
    qml/pages/rules/RuleRow.qml
    qml/pages/rules/RuleSectionList.qml
    qml/pages/rules/RuleStartPicker.qml
    qml/pages/rules/RuleStartTile.qml
    qml/pages/rules/RulesPage.qml
    qml/pages/screens/DisplayMap.qml
    qml/pages/screens/MonitorModePreviews.qml
    qml/pages/screens/MonitorOverview.qml
    qml/pages/screens/MonitorOverviewTile.qml
    qml/pages/screens/MonitorScopeChip.qml
    qml/pages/screens/MonitorStatePage.qml
    qml/pages/screens/PerScreenOverrideHelper.qml
    qml/pages/screens/ScopedSettingsCard.qml
    qml/pages/screens/ScrollingZoneSelectorSection.qml
    qml/pages/screens/VirtualScreenPreview.qml
    qml/pages/screens/VirtualScreensPage.qml
    qml/pages/screens/ZoneSelectorPositionCard.qml
    qml/pages/screens/ZoneSelectorPreviewSizeCard.qml
    qml/pages/screens/ZoneSelectorSection.qml
    qml/pages/scrolling/PresetListEditor.qml
    qml/pages/scrolling/ScrollingColumnsPage.qml
    qml/pages/scrolling/ScrollingDragInsertCard.qml
    qml/pages/scrolling/ScrollingDropIndicatorCard.qml
    qml/pages/scrolling/ScrollingEdgeScrollCard.qml
    qml/pages/scrolling/ScrollingFocusCard.qml
    qml/pages/scrolling/ScrollingOrderingPage.qml
    qml/pages/scrolling/ScrollingQuickShortcutsPage.qml
    qml/pages/scrolling/ScrollingSimplePage.qml
    qml/pages/scrolling/ScrollingStripDirectionCard.qml
    qml/pages/scrolling/ScrollingTabsPage.qml
    qml/pages/scrolling/ScrollingTemplatesPage.qml
    qml/pages/scrolling/ScrollingWindowHandlingCard.qml
    qml/pages/scrolling/ScrollingWindowPage.qml
    qml/pages/scrolling/ScrollingZoneSelectorPage.qml
    qml/pages/shaders/AnimationPreviewPane.qml
    qml/pages/shaders/DecorationChainPreview.qml
    qml/pages/shaders/DecorationPreviewPane.qml
    qml/pages/shaders/ImportDropCard.qml
    qml/pages/shaders/PackEditorBody.qml
    qml/pages/shaders/PackPreview.qml
    qml/pages/shaders/PlacementPreviewCard.qml
    qml/pages/shaders/PlacementPreviewPlaceholder.qml
    qml/pages/shaders/PlacementShaderParamsEditor.qml
    qml/pages/shaders/PointerPackNotices.qml
    qml/pages/shaders/PointerPreviewCanvas.qml
    qml/pages/shaders/PointerPreviewPane.qml
    qml/pages/shaders/PresetRow.qml
    qml/pages/shaders/PreviewCanvas.qml
    qml/pages/shaders/ShaderBrowserCard.qml
    qml/pages/shaders/ShaderBrowserDetailDialog.qml
    qml/pages/shaders/ShaderBrowserPage.qml
    qml/pages/shaders/ShaderSetCard.qml
    qml/pages/shaders/ShaderSetsPage.qml
    qml/pages/snapping/SnappingDragTriggerRow.qml
    qml/pages/snapping/SnappingFocusCard.qml
    qml/pages/snapping/SnappingLayoutsPage.qml
    qml/pages/snapping/SnappingOrderingPage.qml
    qml/pages/snapping/SnappingOverlayBehaviorPage.qml
    qml/pages/snapping/SnappingQuickShortcutsPage.qml
    qml/pages/snapping/SnappingSimplePage.qml
    qml/pages/snapping/SnappingWindowBehaviorPage.qml
    qml/pages/snapping/SnappingWindowHandlingCard.qml
    qml/pages/snapping/SnappingZoneSelectorPage.qml
    qml/pages/snapping/SnappingZoneSpanCard.qml
    qml/pages/tiling/AlgorithmPreview.qml
    qml/pages/tiling/AlgorithmPreviewCard.qml
    qml/pages/tiling/ChainEditor.qml
    qml/pages/tiling/NewAlgorithmDialog.qml
    qml/pages/tiling/TilingAlgorithmPage.qml
    qml/pages/tiling/TilingBehaviorPage.qml
    qml/pages/tiling/TilingFocusCard.qml
    qml/pages/tiling/TilingLibraryPage.qml
    qml/pages/tiling/TilingOrderingPage.qml
    qml/pages/tiling/TilingQuickShortcutsPage.qml
    qml/pages/tiling/TilingSimplePage.qml
    qml/pages/tiling/TilingWindowHandlingCard.qml
    qml/pages/wizard/WizardConfigCard.qml
    qml/pages/wizard/WizardFooter.qml
    qml/pages/wizard/WizardPreviewBadge.qml
    qml/pages/wizard/WizardPreviewFrame.qml
    qml/pages/wizard/WizardStepIndicator.qml
    qml/pages/wizard/WizardTemplateCard.qml
    qml/pages/workspaces/NamedWorkspaceRow.qml
    qml/pages/workspaces/NamedWorkspacesPage.qml
    qml/pages/workspaces/WorkspacesBehaviorPage.qml
    qml/pages/workspaces/WorkspacesShortcutsPage.qml
)

# The singletons of the module. qt_add_qml_module writes the `singleton`
# keyword into the qmldir only when the property is set on the file, so set it
# before the call.
set_source_files_properties(
    qml/PlacementWindow.qml
    qml/components/SmallText.qml
    qml/components/TriggerLabels.qml
    qml/pages/animations/CurvePresets.qml
    qml/pages/layouts/AspectRatioLabels.qml
    qml/pages/layouts/LayoutMenus.qml
    qml/pages/shaders/PreviewCanvas.qml
    PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

# The targets qt_add_qml_module generates add an empty or missing
# `<target>_autogen/include` to their -I list, so a clean build warns (see
# phosphor-zone-rendering).
set_property(DIRECTORY APPEND PROPERTY COMPILE_OPTIONS "-Wno-missing-include-dirs")

qt_add_qml_module(PhosphorPlacementSettings
    URI org.phosphor.placementsettings
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml/org/phosphor/placementsettings
    QML_FILES ${phosphorplacementsettings_QML}
)

# The type registration of qt_add_qml_module includes each header of a QML
# type by its file name only.
target_include_directories(PhosphorPlacementSettings PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/qml
    ${CMAKE_CURRENT_SOURCE_DIR}/src/rules)

# The `placement` control module plugin over the library and its QML module.
# The tests of this repository translate its metadata with a fixture catalog
# (tests/module/test_placement_module_localized.cpp), unless the project
# that adds this tree gives catalogs of its own.
if(PHOSPHOR_ENGINE_LIBS_TESTS AND NOT DEFINED PHOSPHOR_PLACEMENT_SETTINGS_MODULE_TS_FILES)
    set(PHOSPHOR_PLACEMENT_SETTINGS_MODULE_TS_FILES
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/module/data/control-module-placement_de.ts)
    set(PHOSPHOR_PLACEMENT_SETTINGS_MODULE_TS_UNFINISHED ON)
    set(PHOSPHOR_PLACEMENT_SETTINGS_MODULE_TS_FIXTURE ON)
endif()
add_subdirectory(module)
add_subdirectory(snapping-module)
add_subdirectory(tiling-module)
add_subdirectory(scrolling-module)

if(PHOSPHOR_ENGINE_LIBS_TESTS)
    add_subdirectory(tests)
endif()
