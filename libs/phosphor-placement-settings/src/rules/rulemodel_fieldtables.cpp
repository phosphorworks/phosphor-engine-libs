// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The static label tables of RuleModel: the rule-section names and the
// match-field names. Pure enum-to-prose switches with no dependency on the
// label-composition helpers, which is why they split cleanly out of
// rulemodel_labels.cpp when that file reached its size ceiling. The per-leaf
// and per-action label composition, the two summaries built from it, and the
// unknown-action-type fallback all stay there, next to the helpers they use.
//
// Same class as rulemodel.cpp, separate translation unit, no API change.

#include "rulemodel.h"
#include "placementi18n.h"

#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorRules/MatchTypes.h>

namespace PhosphorPlacementSettings {

// The `case Field::X` labels below need the enum name unqualified. Class scope
// does not supply it (the declaration spells the parameter PhosphorRules::Field),
// so the using-declaration is load-bearing, not tidiness.
using PhosphorRules::Field;
namespace MatchField = PhosphorEngineRules::MatchField;

QString RuleModel::sectionLabel(Section section)
{
    switch (section) {
    case Section::Monitor:
        return PlacementI18n::tr("Monitor & Layout");
    case Section::Application:
        return PlacementI18n::tr("Applications");
    case Section::Activity:
        return PlacementI18n::tr("Activities");
    case Section::Animation:
        return PlacementI18n::tr("Animations");
    case Section::Advanced:
        return PlacementI18n::tr("Advanced / Custom");
    case Section::System:
        return PlacementI18n::tr("System");
    }
    return QString();
}

QString RuleModel::fieldLabel(PhosphorRules::Field field)
{
    // The placement fields are registered ids, not enumerators, so they
    // cannot be switch labels.
    if (field == MatchField::IsFloating) {
        return PlacementI18n::tr("Floating");
    }
    if (field == MatchField::IsSnapped) {
        return PlacementI18n::tr("In a zone");
    }
    if (field == MatchField::IsTiled) {
        return PlacementI18n::tr("Tiled");
    }
    if (field == MatchField::Zone) {
        return PlacementI18n::tr("Zone");
    }
    if (field == MatchField::Mode) {
        return PlacementI18n::tr("Mode");
    }
    if (field == MatchField::TiledWindowCount) {
        return PlacementI18n::tr("Number of tiled windows");
    }
    if (field == MatchField::ActiveLayout) {
        return PlacementI18n::tr("Layout");
    }
    switch (field) {
    case Field::AppId:
        return PlacementI18n::tr("App");
    case Field::WindowClass:
        return PlacementI18n::tr("Window class");
    case Field::DesktopFile:
        return PlacementI18n::tr("Desktop file");
    case Field::WindowRole:
        return PlacementI18n::tr("Window role");
    case Field::Pid:
        return PlacementI18n::tr("Process ID");
    case Field::Title:
        return PlacementI18n::tr("Title");
    case Field::WindowType:
        return PlacementI18n::tr("Window type");
    case Field::IsSticky:
        return PlacementI18n::tr("On all workspaces");
    case Field::IsFullscreen:
        return PlacementI18n::tr("Fullscreen");
    case Field::IsMaximized:
        return PlacementI18n::tr("Maximized");
    case Field::IsMinimized:
        return PlacementI18n::tr("Minimized");
    case Field::IsFocused:
        return PlacementI18n::tr("Focused");
    case Field::ScreenId:
        return PlacementI18n::tr("Screen");
    case Field::VirtualDesktop:
        return PlacementI18n::tr("Workspace");
    case Field::Activity:
        return PlacementI18n::tr("Activity");
    case Field::IsTransient:
        return PlacementI18n::tr("Dialog or menu");
    case Field::IsNotification:
        return PlacementI18n::tr("Notification");
    case Field::Width:
        return PlacementI18n::tr("Width");
    case Field::Height:
        return PlacementI18n::tr("Height");
    case Field::KeepAbove:
        return PlacementI18n::tr("Above other windows");
    case Field::KeepBelow:
        return PlacementI18n::tr("Below other windows");
    case Field::SkipTaskbar:
        return PlacementI18n::tr("Hidden from taskbar");
    case Field::SkipPager:
        return PlacementI18n::tr("Hidden from workspace pager");
    case Field::SkipSwitcher:
        return PlacementI18n::tr("Hidden from window switcher");
    case Field::IsModal:
        return PlacementI18n::tr("Modal dialog");
    case Field::HasDecoration:
        return PlacementI18n::tr("Title bar and border");
    case Field::IsResizable:
        return PlacementI18n::tr("Resizable");
    case Field::IsMovable:
        return PlacementI18n::tr("Movable");
    case Field::IsMaximizable:
        return PlacementI18n::tr("Maximizable");
    case Field::PositionX:
        return PlacementI18n::tr("Distance from left");
    case Field::PositionY:
        return PlacementI18n::tr("Distance from top");
    case Field::CaptionNormal:
        return PlacementI18n::tr("Title without suffix");
    case Field::WindowTag:
        return PlacementI18n::tr("Window tag");
    case Field::ScreenOrientation:
        return PlacementI18n::tr("Screen orientation");
    case Field::ScreenWidth:
        return PlacementI18n::tr("Screen width");
    case Field::ScreenHeight:
        return PlacementI18n::tr("Screen height");
    case Field::ScreenAspectRatio:
        return PlacementI18n::tr("Screen shape");
    case Field::ColorScheme:
        return PlacementI18n::tr("Dark mode");
    }
    return QString();
}

} // namespace PhosphorPlacementSettings
