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
#include "utils/placementipcclient.h"

#include <PhosphorAnimation/AnimationShaderRegistry.h>
#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorShaders/ShaderRegistry.h>
#include <PhosphorSurface/SurfaceShaderRegistry.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QtTypes>

#include <deque>
#include <utility>

namespace PhosphorPlacementSettings::RuleLookups {

namespace {

constexpr QLatin1StringView kMirrorObjectName("phosphor_window_rules_held_mirror");

/// Keeps an asynchronous mirror of rules.status().windowRulesHeldOnRenumber
/// over the shared PlacementIpcClient and serializes desktop-renumber events
/// behind a fresh async rules.status() read so RuleController::renumberDesktops
/// never races against a simultaneous held-state flip and never blocks the GUI.
class WindowRulesHeldMirror : public QObject
{
public:
    WindowRulesHeldMirror(PlacementIpcClient* ipc, RuleController* controller)
        : QObject(controller)
        , m_ipc(ipc)
        , m_controller(controller)
    {
        setObjectName(QString(kMirrorObjectName));
        if (!m_ipc) {
            return;
        }
        m_rulesSub = m_ipc->subscribe(PhosphorPlacementIpc::Target::Rules, PhosphorPlacementIpc::Event::Changed);
        connect(m_ipc, &PlacementIpcClient::ready, this, [this] {
            refresh();
        });
        connect(m_ipc, &PlacementIpcClient::disconnected, this, [this](const QString&) {
            ++m_requestGen;
            flushPendingRemapsWithCachedState();
            m_held = false;
        });
        connect(m_ipc, &PlacementIpcClient::eventReceived, this,
                [this](const QString& target, const QString& signalName, const QJsonArray&) {
                    if (target == PhosphorPlacementIpc::Target::Rules
                        && signalName == PhosphorPlacementIpc::Event::Changed) {
                        refresh();
                    }
                });
        if (m_ipc->isConnected()) {
            refresh();
        }
    }

    ~WindowRulesHeldMirror() override
    {
        stop();
    }

    [[nodiscard]] bool isHeld() const
    {
        return m_held;
    }

    void handleDesktopsRenumbered(const PhosphorEngine::DesktopRemap& remap)
    {
        if (!m_controller) {
            return;
        }
        if (!m_ipc || !m_ipc->isConnected()) {
            m_controller->renumberDesktops(remap);
            return;
        }
        m_pendingRemaps.push_back(remap);
        if (!m_remapInFlight) {
            dispatchNextRemap();
        }
    }

    void stop()
    {
        ++m_requestGen;
        m_held = false;
        m_remapInFlight = false;
        m_pendingRemaps.clear();
        m_controller.clear();
        if (m_ipc) {
            if (m_rulesSub != 0) {
                m_ipc->unsubscribe(m_rulesSub);
                m_rulesSub = 0;
            }
            m_ipc->disconnect(this);
            m_ipc.clear();
        }
    }

private:
    void flushPendingRemapsWithCachedState()
    {
        m_remapInFlight = false;
        if (!m_controller) {
            m_pendingRemaps.clear();
            return;
        }
        auto pending = std::move(m_pendingRemaps);
        m_pendingRemaps.clear();
        QPointer<RuleController> controller(m_controller);
        for (const PhosphorEngine::DesktopRemap& remap : pending) {
            if (!controller) {
                return;
            }
            controller->renumberDesktops(remap);
        }
    }

    void dispatchNextRemap()
    {
        if (m_pendingRemaps.empty() || !m_controller) {
            m_remapInFlight = false;
            m_pendingRemaps.clear();
            return;
        }
        if (!m_ipc || !m_ipc->isConnected()) {
            flushPendingRemapsWithCachedState();
            return;
        }
        m_remapInFlight = true;
        const quint64 gen = ++m_requestGen;
        QPointer<WindowRulesHeldMirror> self(this);
        QPointer<RuleController> controller(m_controller);
        m_ipc->call(
            PhosphorPlacementIpc::Target::Rules, QLatin1StringView("status"), {}, this,
            [self, controller, gen](const PhosphorIpc::IpcReply& reply) {
                if (!self || !controller || gen != self->m_requestGen) {
                    return;
                }
                if (!reply.isError() && reply.result.isObject()) {
                    self->m_held =
                        reply.result.toObject().value(QLatin1StringView("windowRulesHeldOnRenumber")).toBool(false);
                }
                self->m_remapInFlight = false;
                if (self->m_pendingRemaps.empty()) {
                    return;
                }
                const PhosphorEngine::DesktopRemap next = std::move(self->m_pendingRemaps.front());
                self->m_pendingRemaps.pop_front();
                controller->renumberDesktops(next);
                if (self && !self->m_remapInFlight && !self->m_pendingRemaps.empty()) {
                    self->dispatchNextRemap();
                }
            });
    }

    void refresh()
    {
        if (m_remapInFlight) {
            return;
        }
        const quint64 gen = ++m_requestGen;
        if (!m_ipc || !m_ipc->isConnected()) {
            m_held = false;
            return;
        }
        m_ipc->call(PhosphorPlacementIpc::Target::Rules, QLatin1StringView("status"), {}, this,
                    [this, gen](const PhosphorIpc::IpcReply& reply) {
                        if (gen != m_requestGen) {
                            return;
                        }
                        if (reply.isError() || !reply.result.isObject()) {
                            m_held = false;
                            return;
                        }
                        m_held =
                            reply.result.toObject().value(QLatin1StringView("windowRulesHeldOnRenumber")).toBool(false);
                    });
    }

    QPointer<PlacementIpcClient> m_ipc;
    QPointer<RuleController> m_controller;
    int m_rulesSub = 0;
    quint64 m_requestGen = 0;
    bool m_held = false;
    bool m_remapInFlight = false;
    std::deque<PhosphorEngine::DesktopRemap> m_pendingRemaps;
};

void detachMirror(RuleController& rules)
{
    const QList<QObject*> children = rules.children();
    for (QObject* child : children) {
        if (child && child->objectName() == kMirrorObjectName) {
            if (auto* mirror = static_cast<WindowRulesHeldMirror*>(child)) {
                mirror->stop();
                mirror->setObjectName(QString());
                mirror->deleteLater();
            }
        }
    }
}

} // namespace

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
    // Cached asynchronously from rules.status() and refreshed before applying
    // desktop-renumber events, so renumbering observes live held state without
    // blocking the GUI thread.
    detachMirror(rules);
    if (sources.ipc != nullptr) {
        QObject::disconnect(catalog, &SettingsCatalog::desktopsRenumbered, controller,
                            &RuleController::renumberDesktops);
        QPointer<WindowRulesHeldMirror> mirror(new WindowRulesHeldMirror(sources.ipc, &rules));
        rules.setWindowRulesHeldProvider([mirror] {
            return mirror && mirror->isHeld();
        });
        QObject::connect(catalog, &SettingsCatalog::desktopsRenumbered, mirror,
                         [mirror](const PhosphorEngine::DesktopRemap& remap) {
                             if (mirror) {
                                 mirror->handleDesktopsRenumbered(remap);
                             }
                         });
    } else {
        rules.setWindowRulesHeldProvider([] {
            return false;
        });
        // Not a label: the staged rules follow their desktops through a
        // renumber, as the daemon's saved rules do. The catalog is the source
        // of the desktop ids that this file reads already.
        QObject::connect(catalog, &SettingsCatalog::desktopsRenumbered, controller, &RuleController::renumberDesktops,
                         Qt::UniqueConnection);
    }
}

void clear(RuleController& rules)
{
    // The label helpers (leafLabel in rulemodel_matchlabels.cpp, actionLabel
    // in rulemodel_labels.cpp) treat empty lookups as identity, so clearing
    // is the safe contract. The curve resolver is QML-installed and captures
    // only RuleController-owned state, so it is left alone.
    detachMirror(rules);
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
    // Re-emit the label roles once against the now-empty (identity)
    // lookups, so anything that paints during teardown reads raw ids
    // consistently rather than a mix of resolved and raw labels.
    if (rules.model()) {
        rules.model()->refreshLabels();
    }
}

} // namespace PhosphorPlacementSettings::RuleLookups
