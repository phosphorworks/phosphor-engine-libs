// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// RuleLookups::install and clear: the wiring of the label functions in
// rulelookups.cpp to the data that they read. Split from rulelookups.cpp so
// a test of the pure functions does not link the pages and the registries.

#include "rulelookups.h"

#include "pages/animationspagecontroller.h"
#include "pages/monitorscope.h"
#include "pages/namedworkspaces.h"
#include "pages/settingscatalog.h"
#include "rules/rulecontroller.h"
#include "rules/rulepickeroptions.h"
#include "utils/dbusutils.h"

#include <PhosphorAnimation/AnimationShaderRegistry.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorShaders/ShaderRegistry.h>
#include <PhosphorSurface/SurfaceShaderRegistry.h>
#include <PhosphorZones/LayoutRegistry.h>

namespace PhosphorPlacementSettings::RuleLookups {

void install(RuleController& rules, const Sources& sources)
{
    // The lookups read live state on every call, so they are installed
    // exactly once. An upstream change does not re-install them: it reaches
    // RuleModel::refreshLabels() through the connections at the end, which
    // emits a single dataChanged covering every label-derived role.
    const SettingsCatalog* catalog = &sources.catalog;
    const MonitorScope* scope = &sources.scope;
    const NamedWorkspaces* workspaces = &sources.workspaces;
    const Settings* settings = &sources.settings;
    const PhosphorZones::LayoutRegistry* layouts = &sources.layouts;
    const PhosphorAnimationShaders::AnimationShaderRegistry* animationShaders = &sources.animationShaders;
    const AnimationsPageController* animations = &sources.animations;
    const PhosphorShaders::ShaderRegistry* overlayShaders = &sources.overlayShaders;
    const PhosphorSurfaceShaders::SurfaceShaderRegistry* surfaceShaders = &sources.surfaceShaders;
    RuleController* controller = &rules;

    rules.setScreenLookup([scope](const QString& screenId) {
        return screenLabel(scope->screens(), screenId);
    });
    rules.setActivityLookup([catalog](const QString& activityId) {
        return activityLabel(catalog->activities(), activityId);
    });
    rules.setVirtualDesktopLookup([catalog](const QString& desktopNumber) {
        return virtualDesktopLabel(catalog->virtualDesktopNames(), desktopNumber);
    });
    // RouteToWorkspace targets a named entry by its persistent id. The summary
    // shows that entry's CURRENT name, so a rename shows up on the rule at
    // once. An id no entry carries resolves to empty, and the summary falls
    // back to the name the action stored.
    rules.setWorkspaceLookup([workspaces](const QString& entryId) {
        return workspaces->name(entryId);
    });
    // Distinct zone names for the SnapToZone "Zone names" picker, read from the
    // registry's Zone objects because the LayoutPreview list carries no zone
    // names. Refreshed from the registry's layoutsChanged handler. The
    // controller emits only on change.
    rules.setZoneNamesProvider([layouts] {
        return zoneNames(layouts->layouts());
    });
    // Zone (snap-zone UUID) → the "<layout> — <zone>" label the Zone picker
    // shows for it, read from the RuleController's cached zone options, so the
    // rule list, the read-only tree and the picker share one label for every
    // zone, including the suffix a same-named layout carries.
    rules.setZoneLookup([controller](const QString& zoneId) {
        return zoneLabel(controller->zoneMatchOptions(), zoneId);
    });
    // The zone lookup above reads the option list, and a zone rename changes
    // that list without changing the layout list (LayoutPreview carries no
    // zone names), so layoutsChanged alone would leave the rule list's Zone
    // labels stale. Connected before the provider is installed, so the first
    // publish below already re-renders the rule list.
    const auto refresh = [controller] {
        if (controller->model()) {
            controller->model()->refreshLabels();
        }
    };
    QObject::connect(controller, &RuleController::zoneMatchOptionsChanged, controller, refresh);
    // Every zone of every local manual layout, for the Zone condition's picker
    // and, through the lookup above, the rule list. Built by
    // RulePickerOptions::zoneMatchOptions, which documents the id form, the
    // labels and the order.
    rules.setZoneMatchOptionsProvider([layouts] {
        return RulePickerOptions::zoneMatchOptions(layouts->layouts());
    });
    // The layout list is the union of three id families: snapping layouts
    // (UUID-keyed), autotile entries ("autotile:<token>" or the bare token)
    // and scrolling templates (UUID-keyed in their own namespace). The rules
    // side strips the "scrolling:" prefix before calling in, so one lookup
    // serves snapping layouts and templates.
    rules.setSnappingLayoutLookup([catalog](const QString& id) {
        return layoutLabel(catalog->layouts(), id);
    });
    rules.setTilingAlgorithmLookup([catalog](const QString& token) {
        return tilingAlgorithmLabel(catalog->layouts(), token);
    });
    // OverrideAnimationShader actions store an effect id ("dissolve"). The
    // name comes from the same registry that the rule editor's shader picker
    // reads. An unknown id round-trips verbatim.
    rules.setShaderEffectLookup([animationShaders](const QString& effectId) {
        if (effectId.isEmpty() || !animationShaders->hasEffect(effectId)) {
            return effectId;
        }
        const QString name = animationShaders->effect(effectId).name;
        return name.isEmpty() ? effectId : name;
    });
    // The per-event animation overrides carry a profile path ("window.open").
    rules.setAnimationEventLookup([animations](const QString& path) {
        if (path.isEmpty()) {
            return path;
        }
        const QString label = animationEventLabel(animations->eventSections(), path);
        if (!label.isEmpty()) {
            return label;
        }
        const QString eventLabel = animations->eventLabel(path);
        return eventLabel.isEmpty() ? path : eventLabel;
    });
    // OverrideOverlayShader stores an overlay shader id. Unknown ids
    // round-trip verbatim (registry miss → empty name → raw id).
    rules.setOverlayShaderLookup([overlayShaders](const QString& effectId) {
        if (effectId.isEmpty()) {
            return effectId;
        }
        const QString name = overlayShaders->shader(effectId).name;
        return name.isEmpty() ? effectId : name;
    });
    // OverrideDecorationChain stores surface-pack ids ("frosted-glass").
    rules.setDecorationPackLookup([surfaceShaders](const QString& packId) {
        if (packId.isEmpty() || !surfaceShaders->hasEffect(packId)) {
            return packId;
        }
        const QString name = surfaceShaders->effect(packId).name;
        return name.isEmpty() ? packId : name;
    });
    // The monitor overview's two inputs that are not rules. The color scheme
    // is this process's palette, which follows the same session theme the
    // daemon classifies.
    rules.setColorSchemeProvider([] {
        return Settings::systemColorSchemeToken();
    });
    rules.setDefaultAssignmentProvider([settings, layouts] {
        return defaultAssignment(*settings, [layouts](const QUuid& id) {
            return layouts->layoutById(id) != nullptr;
        });
    });

    QObject::connect(scope, &MonitorScope::screensChanged, controller, refresh);
    QObject::connect(catalog, &SettingsCatalog::activitiesChanged, controller, refresh);
    QObject::connect(catalog, &SettingsCatalog::layoutsChanged, controller, refresh);
    // The desktop label reads the names live, so a rename refreshes too.
    QObject::connect(catalog, &SettingsCatalog::virtualDesktopsChanged, controller, refresh);
    // The workspace label reads the named list live. A rename or removal there
    // changes what a RouteToWorkspace summary shows.
    QObject::connect(workspaces, &NamedWorkspaces::namedChanged, controller, refresh);
    // A pack rescan (a new effect, or one removed) can change an id → name
    // mapping.
    QObject::connect(animationShaders, &PhosphorAnimationShaders::AnimationShaderRegistry::effectsChanged, controller,
                     refresh);
    QObject::connect(surfaceShaders, &PhosphorSurfaceShaders::SurfaceShaderRegistry::effectsChanged, controller,
                     refresh);
    QObject::connect(overlayShaders, &PhosphorShaders::ShaderRegistry::shadersChanged, controller, refresh);
    // The daemon's own record of its last renumber, not the enable key:
    // dynamic workspaces can be enabled and still not run. One blocking call
    // for each renumber. When the daemon does not answer, the provider
    // returns false and renumberDesktops moves every rule. The answer is the
    // daemon's LAST renumber: when a second renumber follows before this
    // call and the workspace controller started or stopped between the two,
    // the page moves the first one's rules by the second one's filter.
    rules.setConversionWaitProvider([settings] {
        return settings->configWaitsForConversion();
    });
    rules.setWindowRulesHeldProvider([] {
        const QDBusMessage reply = DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::Rules),
                                                          QStringLiteral("windowRulesHeldOnRenumber"));
        return reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()
            && reply.arguments().constFirst().toBool();
    });
    // Not a label: the staged rules follow their desktops through a
    // renumber, as the daemon's saved rules do. The catalog is the source
    // of the desktop ids that this file reads already.
    QObject::connect(catalog, &SettingsCatalog::desktopsRenumbered, controller, &RuleController::renumberDesktops);
}

void clear(RuleController& rules)
{
    // The label helpers (leafLabel in rulemodel_matchlabels.cpp, actionLabel
    // in rulemodel_labels.cpp) treat empty lookups as identity, so clearing
    // is the safe contract. The curve resolver is QML-installed and captures
    // only RuleController-owned state, so it is left alone.
    rules.setScreenLookup({});
    rules.setActivityLookup({});
    rules.setZoneLookup({});
    // The zone-name and zone-option providers walk the layout registry. The
    // controller keeps their last lists.
    rules.setZoneNamesProvider({});
    rules.setZoneMatchOptionsProvider({});
    rules.setVirtualDesktopLookup({});
    rules.setWorkspaceLookup({});
    rules.setSnappingLayoutLookup({});
    rules.setTilingAlgorithmLookup({});
    rules.setShaderEffectLookup({});
    rules.setAnimationEventLookup({});
    rules.setOverlayShaderLookup({});
    rules.setDecorationPackLookup({});
    rules.setDefaultAssignmentProvider({});
    rules.setColorSchemeProvider({});
    rules.setWindowRulesHeldProvider({});
    rules.setConversionWaitProvider({});
    // Re-emit the label roles once against the now-empty (identity)
    // lookups, so anything that paints during teardown reads raw ids
    // consistently rather than a mix of resolved and raw labels.
    if (rules.model()) {
        rules.model()->refreshLabels();
    }
}

} // namespace PhosphorPlacementSettings::RuleLookups
