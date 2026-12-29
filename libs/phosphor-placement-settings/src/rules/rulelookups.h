// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QUuid>
#include <QVariantList>

#include <PhosphorZones/AssignmentEntry.h>

#include <functional>

#include "placementsettingsnamespace.h"

namespace PhosphorEngineRuntime {
class Settings;
}
namespace PhosphorZones {
class Layout;
class LayoutRegistry;
}
namespace PhosphorAnimationShaders {
class AnimationShaderRegistry;
}
namespace PhosphorSurfaceShaders {
class SurfaceShaderRegistry;
}
namespace PhosphorShaders {
class ShaderRegistry;
}
namespace PhosphorPlacementControlCore {
class PlacementIpcClient;
}

namespace PhosphorPlacementSettings {

class AnimationsPageController;
class MonitorScope;
class NamedWorkspaces;
class RuleController;
class SettingsCatalog;

/// The label lookups of the rule list: how a rule summary names a screen,
/// an activity, a desktop, a zone, a layout, an algorithm, a shader pack or
/// an animation event, instead of showing its raw id. Each label is a pure
/// function over the data that names it. Each one gives @p id (or empty, as
/// documented) back for an id it does not know, so a rule that names a
/// deleted item still reads.
namespace RuleLookups {

/// The display label of the screen whose `name` or `screenId` is @p screenId
/// (case ignored, as the rule engine's Equals ignores it).
QString screenLabel(const QVariantList& screens, const QString& screenId);
/// The name of the activity whose `id` is @p activityId (case ignored).
QString activityLabel(const QVariantList& activities, const QString& activityId);
/// The name of the 1-based desktop @p desktopNumber. Empty for a number out
/// of range or not a number, so the summary shows the bare number.
QString virtualDesktopLabel(const QStringList& names, const QString& desktopNumber);
/// The `displayName` of the layout list row whose `id` is @p id. The list
/// holds the snapping layouts, the autotile rows and the scrolling
/// templates.
QString layoutLabel(const QVariantList& layouts, const QString& id);
/// The label of a tiling algorithm. Actions store the bare token ("bsp"),
/// and the layout list keys autotile rows as "autotile:<token>", so the
/// prefixed id is tried first, then the bare token.
QString tilingAlgorithmLabel(const QVariantList& layouts, const QString& algorithmToken);
/// The `displayName` of the zone option whose `id` is @p zoneId (case
/// ignored).
QString zoneLabel(const QVariantList& zoneOptions, const QString& zoneId);
/// The distinct zone names of @p layouts for the "Zone names" picker:
/// trimmed, no name that the rule validator refuses, deduplicated on the
/// case-folded name with the first spelling kept, in locale order.
QStringList zoneNames(const QList<PhosphorZones::Layout*>& layouts);
/// "Section · Event" for the animation event @p path, from the event
/// sections of the animations page, as the rule editor's read-only row
/// shows it, or the event label alone in a section with no label. Empty
/// when no section lists the path as an event.
QString animationEventLabel(const QVariantList& eventSections, const QString& path);
/// The global default a screen falls back to when a rule fills a layout
/// slot but none sets the engine mode, as the daemon's level-1 default
/// (LayoutRegistry::resolveDefaultAssignmentEntry) gives it: nothing while
/// the default is suppressed, Snapping with the default layout while
/// snapping is on (a layout that @p layoutExists does not know reads as no
/// layout, and the reserved no-layout word passes through), else Autotile
/// with the default algorithm while autotiling is on and one is set.
PhosphorZones::AssignmentEntry defaultAssignment(const Settings& settings,
                                                 const std::function<bool(const QUuid&)>& layoutExists);

/// The data that the lookups read. Each object outlives @p rules, or
/// clear() runs before it goes.
struct Sources
{
    const SettingsCatalog& catalog;
    const MonitorScope& scope;
    const NamedWorkspaces& workspaces;
    const Settings& settings;
    const PhosphorZones::LayoutRegistry& layouts;
    const PhosphorAnimationShaders::AnimationShaderRegistry& animationShaders;
    const AnimationsPageController& animations;
    const PhosphorShaders::ShaderRegistry& overlayShaders;
    const PhosphorSurfaceShaders::SurfaceShaderRegistry& surfaceShaders;
    PlacementIpcClient* ipc = nullptr;
};

/// Installs every lookup and provider on @p rules, once, and refreshes the
/// labels of the rule list when a source changes.
void install(RuleController& rules, const Sources& sources);
/// Removes every lookup and provider that install() set, and renders the
/// labels once more with none, so a paint during teardown reads raw ids.
void clear(RuleController& rules);

} // namespace RuleLookups

} // namespace PhosphorPlacementSettings
