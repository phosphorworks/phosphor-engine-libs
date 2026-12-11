// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// AnimationsPageController path-discovery helpers — small Q_INVOKABLE readers
// (`eventPathAcceptsWindowRules`, `sectionForPath`, `eventLabel`,
// `parentChain`) and the translated segment-label table (`segmentLabel`) that
// turn event-profile paths into UI taxonomy. Same class as
// animationspagecontroller.cpp, separate TU.

#include "animationspagecontroller.h"
#include "animations_controller_detail.h"

#include "placementi18n.h"

#include <PhosphorAnimation/ProfilePaths.h>
#include <PhosphorAnimation/ShaderProfileTree.h>

#include <QLatin1Char>
#include <QLatin1String>

namespace PhosphorPlacementSettings {

bool AnimationsPageController::eventPathAcceptsWindowRules(const QString& path) const
{
    return PhosphorAnimation::ProfilePaths::eventPathResolvesPerWindow(path);
}

QString AnimationsPageController::sectionForPath(const QString& path) const
{
    if (path.isEmpty())
        return {};
    const int dot = path.indexOf(QLatin1Char('.'));
    const QString topLevel = dot < 0 ? path : path.left(dot);

    // Merge osd.*, popup.*, and panel.* into the "overlays" UI section.
    if (topLevel == QLatin1String("osd") || topLevel == QLatin1String("popup") || topLevel == QLatin1String("panel"))
        return QStringLiteral("overlays");

    // Merge cursor.* into the "widget" UI section.
    if (topLevel == QLatin1String("cursor"))
        return QStringLiteral("widget");

    return topLevel;
}

QString AnimationsPageController::segmentLabel(const QString& segment)
{
    // Every segment of the built-in taxonomy (PhosphorAnimation::ProfilePaths)
    // plus the merged "overlays" UI section, translated. The English source is
    // the title-cased form humanizeSegment would produce, so the two agree for
    // a translator-less run; a segment outside this table (a plugin-added path)
    // falls back to that mechanical form rather than to the raw token.
    //
    // PATH SEGMENTS ONLY. This table once also carried the event-CLASS tokens
    // (fade, geometry, strip, tab, window-morph), which no caller can reach:
    // the two are eventLabel (a path's last segment) and eventSections (a
    // section key from sectionForPath), and neither ever yields a class token.
    // They were shipped to translators as strings that render nowhere. The
    // class tokens the user does see come from ShaderBrowserPage's own
    // typeCatalog, which spells them differently on purpose.
    if (segment == QLatin1String("accordionCollapse")) {
        return PlacementI18n::tr("Accordion Collapse", "animation event or section");
    }
    if (segment == QLatin1String("accordionExpand")) {
        return PlacementI18n::tr("Accordion Expand", "animation event or section");
    }
    if (segment == QLatin1String("appearance")) {
        return PlacementI18n::tr("Appearance", "animation event or section");
    }
    if (segment == QLatin1String("appletPopup")) {
        return PlacementI18n::tr("Applet Popup", "animation event or section");
    }
    if (segment == QLatin1String("badgeHide")) {
        return PlacementI18n::tr("Badge Hide", "animation event or section");
    }
    if (segment == QLatin1String("badgePulse")) {
        return PlacementI18n::tr("Badge Pulse", "animation event or section");
    }
    if (segment == QLatin1String("badgeShow")) {
        return PlacementI18n::tr("Badge Show", "animation event or section");
    }
    if (segment == QLatin1String("border")) {
        return PlacementI18n::tr("Border", "animation event or section");
    }
    if (segment == QLatin1String("cheatsheet")) {
        return PlacementI18n::tr("Cheatsheet", "animation event or section");
    }
    if (segment == QLatin1String("click")) {
        return PlacementI18n::tr("Click", "animation event or section");
    }
    if (segment == QLatin1String("close")) {
        return PlacementI18n::tr("Close", "animation event or section");
    }
    if (segment == QLatin1String("cursor")) {
        return PlacementI18n::tr("Cursor", "animation event or section");
    }
    if (segment == QLatin1String("desktop")) {
        return PlacementI18n::tr("Desktop", "animation event or section");
    }
    if (segment == QLatin1String("dim")) {
        return PlacementI18n::tr("Dim", "animation event or section");
    }
    if (segment == QLatin1String("editor")) {
        return PlacementI18n::tr("Editor", "animation event or section");
    }
    if (segment == QLatin1String("fadeIn")) {
        return PlacementI18n::tr("Fade In", "animation event or section");
    }
    if (segment == QLatin1String("fadeOut")) {
        return PlacementI18n::tr("Fade Out", "animation event or section");
    }
    if (segment == QLatin1String("fast")) {
        return PlacementI18n::tr("Fast", "animation event or section");
    }
    if (segment == QLatin1String("focus")) {
        return PlacementI18n::tr("Focus", "animation event or section");
    }
    if (segment == QLatin1String("global")) {
        return PlacementI18n::tr("Global", "animation event or section");
    }
    if (segment == QLatin1String("hide")) {
        return PlacementI18n::tr("Hide", "animation event or section");
    }
    if (segment == QLatin1String("hover")) {
        return PlacementI18n::tr("Hover", "animation event or section");
    }
    if (segment == QLatin1String("layoutPicker")) {
        return PlacementI18n::tr("Layout Picker", "animation event or section");
    }
    if (segment == QLatin1String("layoutSwitch")) {
        return PlacementI18n::tr("Layout Switch", "animation event or section");
    }
    if (segment == QLatin1String("maximize")) {
        return PlacementI18n::tr("Maximize", "animation event or section");
    }
    if (segment == QLatin1String("minimize")) {
        return PlacementI18n::tr("Minimize", "animation event or section");
    }
    if (segment == QLatin1String("move")) {
        return PlacementI18n::tr("Move", "animation event or section");
    }
    if (segment == QLatin1String("movement")) {
        return PlacementI18n::tr("Movement", "animation event or section");
    }
    if (segment == QLatin1String("open")) {
        return PlacementI18n::tr("Open", "animation event or section");
    }
    if (segment == QLatin1String("osd")) {
        return PlacementI18n::tr("OSD", "animation event or section");
    }
    if (segment == QLatin1String("overlays")) {
        return PlacementI18n::tr("Overlays", "animation event or section");
    }
    if (segment == QLatin1String("panel")) {
        return PlacementI18n::tr("Panel", "animation event or section");
    }
    if (segment == QLatin1String("peek")) {
        return PlacementI18n::tr("Peek", "animation event or section");
    }
    if (segment == QLatin1String("pop")) {
        return PlacementI18n::tr("Pop", "animation event or section");
    }
    if (segment == QLatin1String("popup")) {
        return PlacementI18n::tr("Popup", "animation event or section");
    }
    if (segment == QLatin1String("press")) {
        return PlacementI18n::tr("Press", "animation event or section");
    }
    if (segment == QLatin1String("progress")) {
        return PlacementI18n::tr("Progress", "animation event or section");
    }
    if (segment == QLatin1String("pulse")) {
        return PlacementI18n::tr("Pulse", "animation event or section");
    }
    if (segment == QLatin1String("reorder")) {
        return PlacementI18n::tr("Reorder", "animation event or section");
    }
    if (segment == QLatin1String("scrolling")) {
        return PlacementI18n::tr("Scrolling", "animation event or section");
    }
    if (segment == QLatin1String("shell")) {
        return PlacementI18n::tr("Shell", "animation event or section");
    }
    if (segment == QLatin1String("show")) {
        return PlacementI18n::tr("Show", "animation event or section");
    }
    if (segment == QLatin1String("slideIn")) {
        return PlacementI18n::tr("Slide In", "animation event or section");
    }
    if (segment == QLatin1String("slideOut")) {
        return PlacementI18n::tr("Slide Out", "animation event or section");
    }
    if (segment == QLatin1String("slow")) {
        return PlacementI18n::tr("Slow", "animation event or section");
    }
    if (segment == QLatin1String("placeIn")) {
        return PlacementI18n::tr("Placed", "animation event or section");
    }
    if (segment == QLatin1String("placeOut")) {
        return PlacementI18n::tr("Released", "animation event or section");
    }
    if (segment == QLatin1String("snapAssist")) {
        return PlacementI18n::tr("Snap Assist", "animation event or section");
    }
    if (segment == QLatin1String("snapIn")) {
        return PlacementI18n::tr("Snap In", "animation event or section");
    }
    if (segment == QLatin1String("snapOut")) {
        return PlacementI18n::tr("Snap Out", "animation event or section");
    }
    if (segment == QLatin1String("snapResize")) {
        return PlacementI18n::tr("Snap Resize", "animation event or section");
    }
    if (segment == QLatin1String("switch")) {
        return PlacementI18n::tr("Switch", "animation event or section");
    }
    if (segment == QLatin1String("tabSwitch")) {
        return PlacementI18n::tr("Tab Switch", "animation event or section");
    }
    if (segment == QLatin1String("tint")) {
        return PlacementI18n::tr("Tint", "animation event or section");
    }
    if (segment == QLatin1String("toggleOff")) {
        return PlacementI18n::tr("Toggle Off", "animation event or section");
    }
    if (segment == QLatin1String("toggleOn")) {
        return PlacementI18n::tr("Toggle On", "animation event or section");
    }
    if (segment == QLatin1String("view")) {
        return PlacementI18n::tr("View", "animation event or section");
    }
    if (segment == QLatin1String("widget")) {
        return PlacementI18n::tr("Widget", "animation event or section");
    }
    if (segment == QLatin1String("window")) {
        return PlacementI18n::tr("Window", "animation event or section");
    }
    if (segment == QLatin1String("zoneHighlight")) {
        return PlacementI18n::tr("Zone Highlight", "animation event or section");
    }
    if (segment == QLatin1String("zoneOverlayFlash")) {
        return PlacementI18n::tr("Zone Overlay Flash", "animation event or section");
    }
    if (segment == QLatin1String("zoneSelector")) {
        return PlacementI18n::tr("Zone Selector", "animation event or section");
    }
    return animations_controller_detail::humanizeSegment(segment);
}

QString AnimationsPageController::eventLabel(const QString& path) const
{
    if (path.isEmpty())
        return {};
    const int dot = path.lastIndexOf(QLatin1Char('.'));
    const QString segment = dot < 0 ? path : path.mid(dot + 1);
    return segmentLabel(segment);
}

QString AnimationsPageController::shaderIsolationRoot(const QString& path) const
{
    return PhosphorAnimationShaders::shaderPathIsolationRoot(path);
}

QStringList AnimationsPageController::parentChain(const QString& path) const
{
    QStringList chain;
    QString cur = path;
    while (!cur.isEmpty()) {
        chain.append(cur);
        cur = PhosphorAnimation::ProfilePaths::parentPath(cur);
    }
    return chain;
}

QStringList AnimationsPageController::parentChainLabels(const QString& path) const
{
    QStringList out;
    for (const QString& step : parentChain(path))
        out.append(eventLabel(step));
    return out;
}

} // namespace PhosphorPlacementSettings
