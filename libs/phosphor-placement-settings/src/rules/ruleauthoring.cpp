// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "ruleauthoring.h"
#include "ruleauthoring_p.h"

#include "rulemodel.h"

#include "placementi18n.h"

#include <PhosphorProtocol/WindowTypeEnum.h>
#include <PhosphorRules/MatchTypes.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorRules/FieldRegistry.h>

#include <QLatin1StringView>
#include <QList>
#include <QLocale>
#include <QSet>

#include <array>

namespace PhosphorPlacementSettings::RuleAuthoring {

namespace {

namespace ActionType = PhosphorEngineRules::ActionType;
namespace MatchField = PhosphorEngineRules::MatchField;
using PhosphorRules::Field;
using PhosphorRules::Operator;

/// Group a match Field into a picker category. The `Field` enum interleaves
/// state and context (e.g. IsMaximized sits after Activity), so the picker
/// groups by THIS classification, never by enum / emit order. The categories
/// are deliberately fine-grained: a single flat "State" bucket is hard to
/// scan, so the window-kind, taskbar/switcher-hint, and
/// placement concepts each get their own top-level fly-out. Items
/// within a category are sorted alphabetically by CategoryMenuButton; only the
/// returned order int controls the relative position of the categories. The
/// order ints below are assigned so the category labels sort alphabetically
/// (Context, Identity, Placement, Size, State, Taskbar & switcher, Type).
PickerCategory fieldCategory(Field f)
{
    // The placement fields are registered ids, not enumerators, so they
    // cannot be switch labels. Placement state of the engines. Named for all three modes, not one:
    // Snapped and Zone are snapping-mode fields, so a "Tiling" heading hid them.
    if (f == MatchField::IsFloating || f == MatchField::IsSnapped || f == MatchField::IsTiled
        || f == MatchField::Zone) {
        return {PlacementI18n::tr("Placement"), 2};
    }
    if (f == MatchField::Mode || f == MatchField::TiledWindowCount || f == MatchField::ActiveLayout) {
        return {PlacementI18n::tr("Context"), 0};
    }
    switch (f) {
    // Who the window is: identifiers a rule matches against.
    case Field::AppId:
    case Field::WindowClass:
    case Field::DesktopFile:
    case Field::WindowRole:
    case Field::Pid:
    case Field::Title:
    case Field::CaptionNormal:
    case Field::WindowTag:
        return {PlacementI18n::tr("Identity"), 1};
    // What kind of window it is (its role/type), not a toggled runtime state.
    case Field::WindowType:
    case Field::IsTransient:
    case Field::IsModal:
    case Field::IsNotification:
        return {PlacementI18n::tr("Type"), 6};
    // Live window-manager state and chrome flags.
    case Field::IsMaximized:
    case Field::IsMinimized:
    case Field::IsFullscreen:
    case Field::IsFocused:
    case Field::KeepAbove:
    case Field::KeepBelow:
    case Field::IsSticky:
    case Field::HasDecoration:
    case Field::IsResizable:
    case Field::IsMovable:
    case Field::IsMaximizable:
        return {PlacementI18n::tr("State"), 4};
    // NETWM "skip" hints: whether the window opts out of the taskbar, pager,
    // or Alt+Tab switcher.
    case Field::SkipTaskbar:
    case Field::SkipPager:
    case Field::SkipSwitcher:
        return {PlacementI18n::tr("Taskbar & switcher"), 5};
    case Field::Width:
    case Field::Height:
    case Field::PositionX:
    case Field::PositionY:
        return {PlacementI18n::tr("Size"), 3};
    case Field::ScreenId:
    case Field::VirtualDesktop:
    case Field::Activity:
    case Field::ScreenOrientation:
    case Field::ScreenWidth:
    case Field::ScreenHeight:
    case Field::ScreenAspectRatio:
    case Field::ColorScheme:
        return {PlacementI18n::tr("Context"), 0};
    }
    return {PlacementI18n::tr("Other"), 99};
}

/// Short, user-facing help for one match Field, surfaced as the hover
/// tooltip on the leaf editor's info icon. Kept concise; the switch is
/// exhaustive so every field, including the picker-hidden ones, has a
/// description.
QString fieldDescription(Field f)
{
    // The placement fields are registered ids, not enumerators, so they
    // cannot be switch labels.
    if (f == MatchField::IsFloating) {
        return PlacementI18n::tr("Whether the window has been floated out of tiling (snapping or tiling mode).");
    }
    if (f == MatchField::IsSnapped) {
        return PlacementI18n::tr(
            "Whether the window is snapped into a zone (manual-zone mode, where tiled windows are not snapped).");
    }
    if (f == MatchField::IsTiled) {
        return PlacementI18n::tr("Whether the window is managed by the tiling engine.");
    }
    if (f == MatchField::Zone) {
        return PlacementI18n::tr(
            "The zone the window is snapped into, in snapping mode. A window spanning several zones counts as being "
            "in the first of them. It suits rules about how a window looks or stacks while it sits in a zone, not "
            "rules about where a window opens.");
    }
    if (f == MatchField::Mode) {
        return PlacementI18n::tr("The engine mode the window is placed by (snapping, tiling or scrolling).");
    }
    if (f == MatchField::TiledWindowCount) {
        return PlacementI18n::tr(
            "How many windows are tiled on this monitor and desktop. Lets a rule switch the tiling algorithm as "
            "windows open and close, for example a centered single-window layout that gives way once a second window "
            "opens.");
    }
    if (f == MatchField::ActiveLayout) {
        return PlacementI18n::tr(
            "The layout currently active on the monitor, or the scrolling template in use there. Lets a rule change "
            "gaps, the overlay or the lock state for the screen showing a given layout or template. It cannot change "
            "which layout is assigned (that would be circular).");
    }
    switch (f) {
    case Field::AppId:
        return PlacementI18n::tr("The application's ID (Wayland app_id / desktop entry), e.g. org.kde.konsole.");
    case Field::WindowClass:
        return PlacementI18n::tr(
            "The window's class as the compositor reports it, which is the WM_CLASS "
            "pair \"resourceName resourceClass\". Konsole, for example, reports "
            "\"konsole konsole\", not just \"konsole\", so use contains or ends with "
            "rather than is.");
    case Field::DesktopFile:
        return PlacementI18n::tr("The application's desktop entry file name.");
    case Field::WindowRole:
        return PlacementI18n::tr("The window's X11 role (WM_WINDOW_ROLE). Empty for Wayland-native windows.");
    case Field::Pid:
        return PlacementI18n::tr("The window's process ID.");
    case Field::Title:
        return PlacementI18n::tr("The window's title-bar text.");
    case Field::WindowType:
        return PlacementI18n::tr("The window's type (Normal, Dialog, Utility, Notification, …).");
    case Field::IsSticky:
        return PlacementI18n::tr("Whether the window is shown on all virtual desktops.");
    case Field::IsFullscreen:
        // Two tr() units, not one edited string: the first sentence predates
        // the clarification and is translated in every shipped locale.
        // Linguist keys on source text, so folding the addition into it
        // would orphan all six translations for the whole tooltip.
        return PlacementI18n::tr("Whether the window is fullscreen.") + QLatin1Char(' ')
            + PlacementI18n::tr("A scrolling window in windowed fullscreen counts as fullscreen here.");
    case Field::IsMinimized:
        return PlacementI18n::tr("Whether the window is minimized.");
    case Field::IsMaximized:
        return PlacementI18n::tr("Whether the window is maximized.");
    case Field::IsFocused:
        return PlacementI18n::tr("Whether the window currently has keyboard focus.");
    case Field::IsTransient:
        return PlacementI18n::tr("Whether the window is a transient (a dialog or popup owned by another window).");
    case Field::IsNotification:
        return PlacementI18n::tr("Whether the window is a notification or on-screen display.");
    case Field::Width:
        return PlacementI18n::tr("The window's width in pixels.");
    case Field::Height:
        return PlacementI18n::tr("The window's height in pixels.");
    case Field::KeepAbove:
        return PlacementI18n::tr("Whether the window is set to stay above other windows (always on top).");
    case Field::KeepBelow:
        return PlacementI18n::tr("Whether the window is set to stay below other windows.");
    case Field::SkipTaskbar:
        return PlacementI18n::tr("Whether the window is hidden from the taskbar.");
    case Field::SkipPager:
        return PlacementI18n::tr("Whether the window is hidden from the pager.");
    case Field::SkipSwitcher:
        return PlacementI18n::tr("Whether the window is hidden from the window switcher (Alt+Tab).");
    case Field::IsModal:
        return PlacementI18n::tr("Whether the window is a modal dialog.");
    case Field::HasDecoration:
        return PlacementI18n::tr("Whether the window has a server-side title-bar and border.");
    case Field::IsResizable:
        return PlacementI18n::tr("Whether the window can be resized.");
    case Field::IsMovable:
        return PlacementI18n::tr("Whether the window can be moved.");
    case Field::IsMaximizable:
        return PlacementI18n::tr("Whether the window can be maximized.");
    case Field::PositionX:
        return PlacementI18n::tr("The window's left-edge X position in pixels.");
    case Field::PositionY:
        return PlacementI18n::tr("The window's top-edge Y position in pixels.");
    case Field::CaptionNormal:
        return PlacementI18n::tr("The window's title without the application-name suffix the window manager adds.");
    case Field::WindowTag:
        return PlacementI18n::tr(
            "The tag that the application gives the window, so that a rule can tell its windows apart. Empty when "
            "the application gives none.");
    case Field::ScreenId:
        return PlacementI18n::tr("The monitor the window is on.");
    case Field::VirtualDesktop:
        return PlacementI18n::tr("The virtual desktop the window is on.");
    case Field::Activity:
        return PlacementI18n::tr("The KDE Activity the window is on.");
    case Field::ScreenOrientation:
        return PlacementI18n::tr(
            "Whether the monitor is in portrait or landscape orientation. Lets a rule pick a different layout or "
            "algorithm on a rotated screen.");
    case Field::ScreenWidth:
        return PlacementI18n::tr(
            "The monitor's width in device pixels, counted before display scaling. A rotated monitor swaps its width "
            "and height. Lets a rule pick a different layout or algorithm when the same monitor runs at another "
            "resolution.");
    case Field::ScreenHeight:
        return PlacementI18n::tr(
            "The monitor's height in device pixels, counted before display scaling. A rotated monitor swaps its width "
            "and height. Lets a rule pick a different layout or algorithm when the same monitor runs at another "
            "resolution.");
    case Field::ScreenAspectRatio:
        return PlacementI18n::tr(
            "The monitor's shape, rounded to the nearest common ratio such as 16:9 or 32:9. Lets a rule pick a "
            "different layout or algorithm when a monitor changes shape, for example when its split mode halves "
            "its width.");
    case Field::ColorScheme:
        return PlacementI18n::tr(
            "Whether the system color scheme is light or dark. Lets a rule pick different gaps, overlay colors or "
            "layouts when the desktop switches between day and night themes. The rules re-apply as soon as the theme "
            "changes.");
    }
    return QString();
}

QString operatorLabelImpl(Operator op)
{
    switch (op) {
    case Operator::Equals:
        return PlacementI18n::tr("is");
    case Operator::Contains:
        return PlacementI18n::tr("contains");
    case Operator::StartsWith:
        return PlacementI18n::tr("starts with");
    case Operator::EndsWith:
        return PlacementI18n::tr("ends with");
    case Operator::Regex:
        return PlacementI18n::tr("matches regex");
    case Operator::AppIdMatches:
        return PlacementI18n::tr("matches app-id");
    case Operator::GreaterThan:
        return PlacementI18n::tr("greater than");
    case Operator::LessThan:
        return PlacementI18n::tr("less than");
    }
    // Wire-string fallback (same convention as paramLabel /
    // actionTypeFallbackLabel): a future operator missing a label entry
    // shows its raw token in the picker instead of a blank row.
    return PhosphorRules::operatorToString(op);
}

/// Single source of truth for WindowType → { int value, wire token, display label },
/// shared by matchFields() (the editor dropdown options) and windowTypeLabel() (the
/// collapsed rule-list summary). Order mirrors WindowTypeEnum.h: Unknown first as
/// the safe default, then Normal as the most common authoring choice.
struct WindowTypeOption
{
    int value;
    QString wire;
    QString label;
};
QList<WindowTypeOption> windowTypeOptions()
{
    struct Entry
    {
        PhosphorProtocol::WindowType type;
        QString label;
    };
    // CTAD deduces the array size from the brace-list, so a new enum value can't
    // silently drop the trailing entry by mismatching a hardcoded size.
    const std::array entries = std::to_array<Entry>({
        {PhosphorProtocol::WindowType::Unknown, PlacementI18n::tr("Unknown")},
        {PhosphorProtocol::WindowType::Normal, PlacementI18n::tr("Normal window")},
        {PhosphorProtocol::WindowType::Dialog, PlacementI18n::tr("Dialog")},
        {PhosphorProtocol::WindowType::Utility, PlacementI18n::tr("Utility")},
        {PhosphorProtocol::WindowType::Toolbar, PlacementI18n::tr("Toolbar")},
        {PhosphorProtocol::WindowType::Splash, PlacementI18n::tr("Splash screen")},
        {PhosphorProtocol::WindowType::Menu, PlacementI18n::tr("Menu")},
        {PhosphorProtocol::WindowType::Tooltip, PlacementI18n::tr("Tooltip")},
        {PhosphorProtocol::WindowType::Notification, PlacementI18n::tr("Notification")},
        {PhosphorProtocol::WindowType::Dock, PlacementI18n::tr("Dock / panel")},
        {PhosphorProtocol::WindowType::Desktop, PlacementI18n::tr("Desktop")},
        {PhosphorProtocol::WindowType::OnScreenDisplay, PlacementI18n::tr("On-screen display")},
        {PhosphorProtocol::WindowType::Popup, PlacementI18n::tr("Popup")},
        {PhosphorProtocol::WindowType::AppletPopup, PlacementI18n::tr("Applet popup")},
    });
    QList<WindowTypeOption> out;
    out.reserve(static_cast<int>(entries.size()));
    for (const auto& e : entries) {
        out.append({static_cast<int>(e.type), PhosphorProtocol::windowTypeToString(e.type), e.label});
    }
    return out;
}

/// Single source for the closed Mode / ScreenOrientation token vocabularies (the
/// stored value IS the wire token), shared by matchFields() (the editor dropdown
/// options) and modeLabel() / orientationLabel() (the collapsed rule-list summary),
/// so the picker and the summary can never drift.
struct ClosedTokenOption
{
    QString wire;
    QString label;
};
QList<ClosedTokenOption> modeOptions()
{
    return {{QStringLiteral("snapping"), PlacementI18n::tr("Snapping")},
            {QStringLiteral("tiling"), PlacementI18n::tr("Tiling")},
            {QStringLiteral("scrolling"), PlacementI18n::tr("Scrolling", "tiling mode name")}};
}
QList<ClosedTokenOption> orientationOptions()
{
    return {{QStringLiteral("landscape"), PlacementI18n::tr("Landscape")},
            {QStringLiteral("portrait"), PlacementI18n::tr("Portrait")}};
}
QList<ClosedTokenOption> colorSchemeOptions()
{
    return {{QStringLiteral("light"), PlacementI18n::tr("Light")}, {QStringLiteral("dark"), PlacementI18n::tr("Dark")}};
}
QString closedTokenLabel(const QList<ClosedTokenOption>& opts, const QString& token)
{
    // Ignoring case, as the engine's Equals compares these leaves, so a
    // hand-edited "DARK" reads as the option it matches.
    for (const ClosedTokenOption& o : opts) {
        if (o.wire.compare(token, Qt::CaseInsensitive) == 0) {
            return o.label;
        }
    }
    // Unknown token (hand-edited rule): round-trip verbatim.
    return token;
}

} // namespace

QString windowTypeLabel(int windowTypeValue)
{
    for (const WindowTypeOption& opt : windowTypeOptions()) {
        if (opt.value == windowTypeValue) {
            return opt.label;
        }
    }
    // Unknown value (hand-edited rule): show the raw int rather than a blank.
    return QString::number(windowTypeValue);
}

QString modeLabel(const QString& modeToken)
{
    return closedTokenLabel(modeOptions(), modeToken);
}

QString orientationLabel(const QString& orientationToken)
{
    return closedTokenLabel(orientationOptions(), orientationToken);
}

QString colorSchemeLabel(const QString& schemeToken)
{
    return closedTokenLabel(colorSchemeOptions(), schemeToken);
}

QString aspectRatioLabel(const QString& token)
{
    for (const PhosphorRules::AspectRatioToken& ratio : PhosphorRules::kAspectRatioTokens) {
        if (token != ratio.token) {
            continue;
        }
        // The ratio itself stays untranslated by design: it is the notation
        // the monitor's display settings and spec sheet print, and every
        // locale reads "16:9" the same way. Only the portrait marker is prose.
        if (ratio.ratio < 1.0) {
            return PlacementI18n::tr("%1 (portrait)", "screen aspect ratio such as 9:16, marked as taller than wide")
                .arg(token);
        }
        return token;
    }
    return token;
}

QString numericMatchValueLabel(PhosphorRules::Field field, qint64 value)
{
    // A process id is an identifier rather than a quantity, so it keeps the
    // plain digits every process list prints.
    if (field == PhosphorRules::Field::Pid) {
        return QString::number(value);
    }
    const QString number = QLocale().toString(value);
    if (field == PhosphorRules::Field::ScreenWidth || field == PhosphorRules::Field::ScreenHeight) {
        return PlacementI18n::tr("%1 px", "a screen size in pixels, such as 2,560 px").arg(number);
    }
    return number;
}

QString templateDisplayLabel(const QString& templateName)
{
    return PlacementI18n::tr("Template: %1").arg(templateName);
}

QString enumOptionLabel(const QString& type, const QString& key, const QString& wireValue)
{
    namespace ActionParam = PhosphorEngineRules::ActionParam;
    if ((type == ActionType::SetEngineMode || type == ActionType::DisableEngine) && key == ActionParam::Mode) {
        if (wireValue == QLatin1String("snapping")) {
            return PlacementI18n::tr("Snapping");
        }
        if (wireValue == QLatin1String("autotile")) {
            // Label "Tiling" like the Mode predicate options: one
            // user-facing word for the engine; only the wire tokens differ
            // ("autotile" action vs "tiling" match, a frozen vocabulary).
            return PlacementI18n::tr("Tiling");
        }
        if (wireValue == QLatin1String("scrolling")) {
            return PlacementI18n::tr("Scrolling", "tiling mode name");
        }
    }
    if (type == ActionType::OverrideOverlayStyle && key == ActionParam::Value) {
        if (wireValue == PhosphorEngineRules::OverlayStyleToken::Rectangles) {
            return PlacementI18n::tr("Zone rectangles");
        }
        if (wireValue == PhosphorEngineRules::OverlayStyleToken::Preview) {
            return PlacementI18n::tr("Layout preview");
        }
    }
    if (type == ActionType::SetInsertPosition && key == ActionParam::Value) {
        if (wireValue == PhosphorEngineRules::InsertPositionToken::End) {
            return PlacementI18n::tr("End of stack");
        }
        if (wireValue == PhosphorEngineRules::InsertPositionToken::AfterFocused) {
            return PlacementI18n::tr("After focused window");
        }
        if (wireValue == PhosphorEngineRules::InsertPositionToken::AsMaster) {
            return PlacementI18n::tr("As master");
        }
    }
    if (type == ActionType::SetOverflowBehavior && key == ActionParam::Value) {
        if (wireValue == PhosphorEngineRules::OverflowBehaviorToken::Float) {
            return PlacementI18n::tr("Float overflow windows");
        }
        if (wireValue == PhosphorEngineRules::OverflowBehaviorToken::Unlimited) {
            return PlacementI18n::tr("Unlimited (no cap)");
        }
        if (wireValue == PhosphorEngineRules::OverflowBehaviorToken::NextScreen) {
            return PlacementI18n::tr("Move to the next screen");
        }
        if (wireValue == PhosphorEngineRules::OverflowBehaviorToken::NextDesktop) {
            return PlacementI18n::tr("Move to the next desktop");
        }
        if (wireValue == PhosphorEngineRules::OverflowBehaviorToken::NextScreenThenDesktop) {
            return PlacementI18n::tr("Move to the next screen, then desktop");
        }
    }
    if (type == ActionType::SetDragBehavior && key == ActionParam::Value) {
        if (wireValue == PhosphorEngineRules::DragBehaviorToken::Float) {
            return PlacementI18n::tr("Float on drag");
        }
        if (wireValue == PhosphorEngineRules::DragBehaviorToken::Reorder) {
            return PlacementI18n::tr("Reorder in stack");
        }
    }
    if (type == ActionType::SetCenterFocusedColumn && key == ActionParam::Value) {
        if (wireValue == PhosphorEngineRules::CenterFocusedColumnToken::Never) {
            return PlacementI18n::tr("Never");
        }
        if (wireValue == PhosphorEngineRules::CenterFocusedColumnToken::Always) {
            return PlacementI18n::tr("Always");
        }
        if (wireValue == PhosphorEngineRules::CenterFocusedColumnToken::OnOverflow) {
            return PlacementI18n::tr("On overflow");
        }
    }
    if (type == ActionType::SetScrollDefaultColumnDisplay && key == ActionParam::Value) {
        if (wireValue == PhosphorEngineRules::ColumnDisplayToken::Normal) {
            return PlacementI18n::tr("Normal");
        }
        if (wireValue == PhosphorEngineRules::ColumnDisplayToken::Tabbed) {
            return PlacementI18n::tr("Tabbed");
        }
    }
    if (type == ActionType::SetTabIndicatorStyle && key == ActionParam::Value) {
        if (wireValue == PhosphorEngineRules::TabIndicatorStyleToken::Chips) {
            return PlacementI18n::tr("Titled chips");
        }
        if (wireValue == PhosphorEngineRules::TabIndicatorStyleToken::Bar) {
            return PlacementI18n::tr("Segment bar");
        }
    }
    if (type == ActionType::SetTabIndicatorPosition && key == ActionParam::Value) {
        if (wireValue == PhosphorEngineRules::TabIndicatorPositionToken::Left) {
            return PlacementI18n::tr("Left");
        }
        if (wireValue == PhosphorEngineRules::TabIndicatorPositionToken::Right) {
            return PlacementI18n::tr("Right");
        }
        if (wireValue == PhosphorEngineRules::TabIndicatorPositionToken::Top) {
            return PlacementI18n::tr("Top");
        }
        if (wireValue == PhosphorEngineRules::TabIndicatorPositionToken::Bottom) {
            return PlacementI18n::tr("Bottom");
        }
    }
    if (type == ActionType::OpenColumnPlacement && key == ActionParam::Value) {
        if (wireValue == PhosphorEngineRules::ColumnPlacementToken::NewColumn) {
            return PlacementI18n::tr("New column");
        }
        if (wireValue == PhosphorEngineRules::ColumnPlacementToken::Consume) {
            return PlacementI18n::tr("Consume into focused column");
        }
        if (wireValue == PhosphorEngineRules::ColumnPlacementToken::Link) {
            return PlacementI18n::tr("Link with focused column");
        }
    }
    if (type == ActionType::SetScrollInsertPosition && key == ActionParam::Value) {
        if (wireValue == PhosphorEngineRules::ScrollInsertPositionToken::RightOfActive) {
            return PlacementI18n::tr("Right of the focused column");
        }
        if (wireValue == PhosphorEngineRules::ScrollInsertPositionToken::LeftOfActive) {
            return PlacementI18n::tr("Left of the focused column");
        }
        if (wireValue == PhosphorEngineRules::ScrollInsertPositionToken::First) {
            return PlacementI18n::tr("Start of the strip");
        }
        if (wireValue == PhosphorEngineRules::ScrollInsertPositionToken::Last) {
            return PlacementI18n::tr("End of the strip");
        }
        if (wireValue == PhosphorEngineRules::ScrollInsertPositionToken::IntoActiveColumn) {
            return PlacementI18n::tr("Into the focused column");
        }
    }
    if (type == ActionType::SetScrollStickyWindowHandling && key == ActionParam::Value) {
        // Same phrasing as the Scrolling settings page's own choices, so the
        // rule and the setting it overrides read alike.
        if (wireValue == PhosphorEngineRules::StickyWindowHandlingToken::TreatAsNormal) {
            return PlacementI18n::tr("Treat as normal windows");
        }
        if (wireValue == PhosphorEngineRules::StickyWindowHandlingToken::RestoreOnly) {
            return PlacementI18n::tr("Restore only");
        }
        if (wireValue == PhosphorEngineRules::StickyWindowHandlingToken::IgnoreAll) {
            return PlacementI18n::tr("Ignore entirely");
        }
    }
    if (type == ActionType::SetScrollStripAxis && key == ActionParam::Value) {
        // Same phrasing as the Strip direction row's own choices
        // (settingsvaluelabels.cpp), so the rule and the setting it overrides
        // read alike.
        if (wireValue == PhosphorEngineRules::StripAxisToken::Auto) {
            return PlacementI18n::tr("Match the screen shape");
        }
        if (wireValue == PhosphorEngineRules::StripAxisToken::Horizontal) {
            return PlacementI18n::tr("Side to side");
        }
        if (wireValue == PhosphorEngineRules::StripAxisToken::Vertical) {
            return PlacementI18n::tr("Top to bottom");
        }
    }
    if (type == ActionType::SetWindowLayer && key == ActionParam::Value) {
        if (wireValue == PhosphorEngineRules::WindowLayerToken::Above) {
            return PlacementI18n::tr("Above other windows");
        }
        if (wireValue == PhosphorEngineRules::WindowLayerToken::Normal) {
            return PlacementI18n::tr("Normal stacking");
        }
        if (wireValue == PhosphorEngineRules::WindowLayerToken::Below) {
            return PlacementI18n::tr("Below other windows");
        }
    }
    return wireValue;
}

QVariantList matchFields()
{
    // Pid and WindowRole are intentionally omitted from the picker.
    // Both are footguns in a persistent rule store:
    //   * Pid is ephemeral. A `Pid equals 12345` predicate matches one
    //     specific process instance and is dead the moment that process
    //     restarts. Surfacing it in the picker invites users to author
    //     rules that silently stop working.
    //   * WindowRole is the X11 WM_WINDOW_ROLE property, empty for every
    //     Wayland-native window and set only by the occasional XWayland
    //     client, so the picker would almost always read as blank.
    // The Field enum keeps both values for back-compat with already-saved
    // rules; only the authoring UI hides them.
    //
    // Iterate every known field (the built-in ones and the registered
    // placement fields, PhosphorRules::allFields) with a deny-set rather than
    // a hand-maintained allow-list: a new field auto-surfaces in the picker
    // unless it's explicitly hidden here. Mirrors the `userAuthorable` filter shape
    // that replaced `kTypes` in `actionTypes()`
    // (ruleauthoring_actions.cpp).
    static const QSet<Field> kHiddenFields = {Field::Pid, Field::WindowRole};
    QVariantList out;
    const QList<Field> fields = PhosphorRules::allFields();
    for (const Field f : fields) {
        if (kHiddenFields.contains(f)) {
            continue;
        }
        QVariantMap entry;
        entry[QStringLiteral("value")] = static_cast<int>(f);
        // The JSON wire string for this field. QML keys off this rather than
        // reconstructing the enum↔string table itself.
        entry[QStringLiteral("wire")] = PhosphorRules::fieldToString(f);
        entry[QStringLiteral("label")] = RuleModel::fieldLabel(f);
        const PickerCategory fcat = fieldCategory(f);
        entry[QStringLiteral("category")] = fcat.label;
        entry[QStringLiteral("categoryOrder")] = fcat.order;
        // One-line help surfaced as the leaf editor's info-icon tooltip.
        entry[QStringLiteral("description")] = fieldDescription(f);
        QString kind = QStringLiteral("string");
        if (f == Field::WindowType) {
            // WindowType is stored as the int underlying the
            // PhosphorProtocol::WindowType enum on the wire. A plain "number" SpinBox
            // left users with no idea what each value meant ("2": Dialog? Utility?),
            // so a dedicated kind renders a dropdown. Options come from the single-source
            // windowTypeOptions() table (also used by the collapsed-summary label).
            kind = QStringLiteral("windowType");
            QVariantList options;
            for (const WindowTypeOption& opt : windowTypeOptions()) {
                QVariantMap option;
                option[QStringLiteral("value")] = opt.value;
                option[QStringLiteral("wire")] = opt.wire;
                option[QStringLiteral("label")] = opt.label;
                options.append(option);
            }
            entry[QStringLiteral("options")] = options;
        } else if (f == Field::VirtualDesktop) {
            // Numeric on the wire (a 1-based desktop number), but the QML editor
            // swaps the bare SpinBox for a desktop-picker ComboBox driven by
            // the desktop names of the `catalog` part, so the user picks "2: Work"
            // rather than typing a number. Must precede the generic numeric branch.
            kind = QStringLiteral("virtualDesktop");
        } else if (PhosphorRules::fieldIsNumeric(f)) {
            kind = QStringLiteral("number");
        } else if (PhosphorRules::fieldIsBool(f)) {
            kind = QStringLiteral("bool");
        } else if (f == Field::ScreenId) {
            // QML editor swaps this for a screen-picker ComboBox driven by
            // the screens of the `catalog` part, so the user sees "LG Ultra HD" not
            // "LG Electronics:LG Ultra HD:115107/vs:0".
            kind = QStringLiteral("screen");
        } else if (f == Field::Activity) {
            // QML editor swaps this for an activity-picker ComboBox driven by
            // the activities of the `catalog` part, so the user sees the activity
            // name not its UUID.
            kind = QStringLiteral("activity");
        } else if (f == MatchField::Mode) {
            // Mode is string-valued on the wire (the placement-mode token), but
            // the vocabulary is closed, so surface a dropdown of the friendly
            // tokens instead of a free-text box. The `options` carry
            // {value, wire, label}; unlike WindowType the value IS the wire
            // string (Mode is a string field, so the rule store keeps the token
            // verbatim).
            kind = QStringLiteral("mode");
            QVariantList options;
            for (const ClosedTokenOption& opt : modeOptions()) {
                QVariantMap option;
                option[QStringLiteral("value")] = opt.wire;
                option[QStringLiteral("wire")] = opt.wire;
                option[QStringLiteral("label")] = opt.label;
                options.append(option);
            }
            entry[QStringLiteral("options")] = options;
        } else if (f == Field::ScreenOrientation) {
            // String-valued on the wire (the orientation token), closed vocabulary,
            // so a dropdown of the friendly tokens, same shape as Mode. The value IS
            // the wire token ("portrait" / "landscape"). Options come from the
            // single-source orientationOptions() table (also used by the summary).
            kind = QStringLiteral("orientation");
            QVariantList options;
            for (const ClosedTokenOption& opt : orientationOptions()) {
                QVariantMap option;
                option[QStringLiteral("value")] = opt.wire;
                option[QStringLiteral("wire")] = opt.wire;
                option[QStringLiteral("label")] = opt.label;
                options.append(option);
            }
            entry[QStringLiteral("options")] = options;
        } else if (f == Field::ScreenAspectRatio) {
            // Closed vocabulary like orientation, read straight from the rules
            // library's own token table so the picker can never offer a ratio
            // the daemon and effect do not stamp. The label is the token with
            // a portrait marker on the taller-than-wide ratios (see
            // aspectRatioLabel for why the token itself is not translated).
            kind = QStringLiteral("aspectRatio");
            QVariantList options;
            for (const PhosphorRules::AspectRatioToken& ratio : PhosphorRules::kAspectRatioTokens) {
                QVariantMap option;
                option[QStringLiteral("value")] = QString(ratio.token);
                option[QStringLiteral("wire")] = QString(ratio.token);
                option[QStringLiteral("label")] = aspectRatioLabel(QString(ratio.token));
                options.append(option);
            }
            entry[QStringLiteral("options")] = options;
        } else if (f == Field::ColorScheme) {
            // Closed light/dark vocabulary, so a dropdown of the friendly
            // tokens, same shape as Mode and ScreenOrientation. The value IS
            // the wire token; options come from the single-source
            // colorSchemeOptions() table (also used by the summary).
            kind = QStringLiteral("colorScheme");
            QVariantList options;
            for (const ClosedTokenOption& opt : colorSchemeOptions()) {
                QVariantMap option;
                option[QStringLiteral("value")] = opt.wire;
                option[QStringLiteral("wire")] = opt.wire;
                option[QStringLiteral("label")] = opt.label;
                options.append(option);
            }
            entry[QStringLiteral("options")] = options;
        } else if (f == MatchField::ActiveLayout) {
            // The value is a layout id (snap UUID, "autotile:<algo>", the
            // bare "scrolling:" sentinel of a template-less Scrolling
            // context, or the prefixed "scrolling:<uuid>" template stamp).
            // The QML editor swaps this for a layout-picker ComboBox driven
            // by `activeLayoutMatchOptions` of the `catalog` part (like the
            // screen / activity pickers), so the user picks a friendly name
            // while the wire value stays the id.
            kind = QStringLiteral("layout");
        } else if (f == MatchField::Zone) {
            // The value is a braced zone UUID. The QML editor swaps this for a
            // zone picker with one submenu per layout, driven by
            // `RuleController::zoneMatchOptions`, so nobody has to copy a UUID
            // out of a layout file by hand.
            kind = QStringLiteral("zone");
        }
        entry[QStringLiteral("valueKind")] = kind;
        out.append(entry);
    }
    return out;
}

QString operatorLabel(Operator op)
{
    // The picker builders below and the collapsed rule-list summary
    // (rulemodel_labels.cpp) now share one vocabulary. They used to disagree
    // by omission rather than by wording: the summary rendered no operator at
    // all, so "Title contains X" and "Title is X" read identically.
    return operatorLabelImpl(op);
}

QVariantList operatorsForField(int fieldValue)
{
    // QML hands us a raw int: a value that is no known field (built-in or
    // registered) must not reach the Field classifiers.
    const Field field = static_cast<Field>(fieldValue);
    if (!PhosphorRules::fieldIsKnown(field)) {
        return {};
    }
    QList<Operator> ops;
    if (field == MatchField::Mode || field == Field::ScreenOrientation || field == Field::ScreenAspectRatio
        || field == MatchField::ActiveLayout || field == MatchField::Zone || field == Field::ColorScheme) {
        // These are string-valued but their vocabulary is closed or opaque
        // (placement mode, portrait/landscape, an aspect ratio, light/dark, a concrete layout
        // id, a zone UUID), so only an exact-token Equals is meaningful. A substring or
        // regex against a closed token set, a layout UUID, or a zone UUID is a
        // footgun the picker cannot author sensibly. Mirrors the WindowType
        // enum treatment.
        ops = {Operator::Equals};
    } else if (PhosphorRules::fieldIsString(field)) {
        ops = {Operator::Equals, Operator::Contains, Operator::StartsWith, Operator::EndsWith, Operator::Regex};
        if (field == Field::AppId) {
            ops.append(Operator::AppIdMatches);
        }
    } else if (PhosphorRules::fieldIsNumeric(field)) {
        ops = {Operator::Equals, Operator::GreaterThan, Operator::LessThan};
    } else if (PhosphorRules::fieldIsBool(field) || field == Field::WindowType) {
        ops = {Operator::Equals};
    }
    QVariantList out;
    for (Operator op : ops) {
        QVariantMap entry;
        entry[QStringLiteral("value")] = static_cast<int>(op);
        // The JSON wire string for this operator. Same contract as matchFields.
        entry[QStringLiteral("wire")] = PhosphorRules::operatorToString(op);
        entry[QStringLiteral("label")] = operatorLabelImpl(op);
        out.append(entry);
    }
    return out;
}

QVariantList allOperators()
{
    // Iterate the whole Operator enum via OperatorCount rather than a
    // hand-maintained list, so a new operator auto-surfaces here (and so widens
    // the leaf editor's operator-column sizing) the moment it's added.
    QVariantList out;
    for (int i = 0; i < PhosphorRules::OperatorCount; ++i) {
        const auto op = static_cast<Operator>(i);
        QVariantMap entry;
        entry[QStringLiteral("value")] = i;
        entry[QStringLiteral("wire")] = PhosphorRules::operatorToString(op);
        entry[QStringLiteral("label")] = operatorLabelImpl(op);
        out.append(entry);
    }
    return out;
}

QString matchValueHint(const QString& op)
{
    // Keyed on the operator wire token: only the operators whose value editor is
    // a plain text box AND whose accepted syntax / matching semantics aren't
    // obvious get a hint. equals / contains / starts-with / ends-with are
    // self-explanatory; the picker / spin-box operators have no free-text field
    // to annotate. The match-side counterpart to the action-side paramHint.
    if (op == PhosphorRules::operatorToString(Operator::Regex)) {
        return PlacementI18n::tr("Regular expression, e.g. ^(firefox|chromium)$");
    }
    if (op == PhosphorRules::operatorToString(Operator::AppIdMatches)) {
        return PlacementI18n::tr("Matches by reverse-DNS segments, so “firefox” also matches “org.mozilla.firefox”.");
    }
    return {};
}

} // namespace PhosphorPlacementSettings::RuleAuthoring
