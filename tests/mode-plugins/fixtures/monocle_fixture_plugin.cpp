// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "monocle_fixture_plugin.h"

#include <PhosphorEngine/IPlacementState.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorRules/RuleAction.h>

#include <QHash>
#include <QJsonObject>
#include <QRect>
#include <QSet>

#include <memory>

namespace {

class MonocleFixtureState final : public PhosphorEngine::IPlacementState
{
public:
    explicit MonocleFixtureState(QString screenId)
        : m_screenId(std::move(screenId))
    {
    }

    QString screenId() const override
    {
        return m_screenId;
    }

    int windowCount() const override
    {
        return m_windows.size();
    }

    QStringList managedWindows() const override
    {
        return m_windows;
    }

    bool containsWindow(const QString& windowId) const override
    {
        return m_windows.contains(windowId) || m_floats.contains(windowId);
    }

    bool isFloating(const QString& windowId) const override
    {
        return m_floats.contains(windowId);
    }

    QStringList floatingWindows() const override
    {
        return m_floats;
    }

    QString placementIdForWindow(const QString& windowId) const override
    {
        return m_windows.contains(windowId) ? QStringLiteral("monocle:top") : QString();
    }

    QStringList m_windows;
    QStringList m_floats;
    QString m_focused;

private:
    QString m_screenId;
};

class MonocleFixtureEngine final : public PhosphorEngine::PlacementEngineBase
{
    Q_OBJECT
public:
    explicit MonocleFixtureEngine(QObject* parent = nullptr)
        : PlacementEngineBase(parent)
    {
    }

    QString engineId() const override
    {
        return QStringLiteral("monocle");
    }

    QString modeId() const override
    {
        return QStringLiteral("monocle");
    }

    bool isEnabled() const noexcept override
    {
        return !m_activeScreens.isEmpty();
    }

    bool isMasterEnabled() const override
    {
        return true;
    }

    bool isActiveOnScreen(const QString& screenId) const override
    {
        return m_activeScreens.contains(screenId);
    }

    QSet<QString> activeScreens() const override
    {
        return m_activeScreens;
    }

    void setActiveScreens(const QSet<QString>& screenIds) override
    {
        const QSet<QString> removed = m_activeScreens - screenIds;
        m_activeScreens = screenIds;
        for (const QString& screenId : removed) {
            auto it = m_states.find(screenId);
            if (it == m_states.end()) {
                continue;
            }
            const QStringList released = it.value()->m_windows + it.value()->m_floats;
            for (const QString& wid : released) {
                m_windowScreen.remove(wid);
            }
            m_states.erase(it);
            if (!released.isEmpty()) {
                Q_EMIT windowsReleased(released, {screenId});
            }
        }
        for (const QString& screenId : screenIds) {
            if (!m_states.contains(screenId)) {
                m_states.insert(screenId, std::make_shared<MonocleFixtureState>(screenId));
            }
            if (!m_presetByScreen.contains(screenId)) {
                m_presetByScreen.insert(screenId, QStringLiteral("focus"));
            }
            Q_EMIT placementChanged(screenId);
        }
    }

    bool shouldClaimContext(const PhosphorEngine::ContextClaimQuery& query) const override
    {
        return !query.contextDisabled && query.assignedModeId == QLatin1StringView("monocle");
    }

    PhosphorEngine::LayoutSupport layoutSupport() const override
    {
        return PhosphorEngine::LayoutSupport::Placement;
    }

    PhosphorEngine::PlacementModeDragModel dragPolicyForScreen(const QString& screenId) const override
    {
        return isActiveOnScreen(screenId) ? PhosphorEngine::PlacementModeDragModel::EngineBypass
                                          : PhosphorEngine::PlacementModeDragModel::Passthrough;
    }

    QString formatActiveLayoutId(const QString& payload) const override
    {
        return QStringLiteral("monocle:") + (payload.isEmpty() ? QStringLiteral("focus") : payload);
    }

    std::optional<QString> parseLayoutId(const QString& id) const override
    {
        const QLatin1StringView prefix("monocle:");
        if (id.startsWith(prefix)) {
            return id.mid(prefix.size());
        }
        return std::nullopt;
    }

    void windowOpened(const QString& windowId, const QString& screenId, int, int) override
    {
        if (!isActiveOnScreen(screenId) || windowId.isEmpty()) {
            return;
        }
        auto& state = m_states[screenId];
        if (!state) {
            state = std::make_shared<MonocleFixtureState>(screenId);
        }
        if (!state->m_windows.contains(windowId)) {
            state->m_windows.append(windowId);
        }
        state->m_floats.removeAll(windowId);
        state->m_focused = windowId;
        m_windowScreen.insert(windowId, screenId);
        Q_EMIT placementChanged(screenId);
    }

    void windowClosed(const QString& windowId) override
    {
        const QString screenId = m_windowScreen.take(windowId);
        if (screenId.isEmpty()) {
            return;
        }
        if (auto state = m_states.value(screenId)) {
            state->m_windows.removeAll(windowId);
            state->m_floats.removeAll(windowId);
            if (state->m_focused == windowId) {
                state->m_focused = state->m_windows.isEmpty() ? QString() : state->m_windows.last();
            }
        }
        Q_EMIT placementChanged(screenId);
    }

    void windowFocused(const QString& windowId, const QString& screenId) override
    {
        if (auto state = m_states.value(screenId)) {
            if (state->m_windows.contains(windowId)) {
                state->m_focused = windowId;
                Q_EMIT placementChanged(screenId);
            }
        }
    }

    bool isWindowTracked(const QString& windowId) const override
    {
        return m_windowScreen.contains(windowId);
    }

    bool isWindowTiled(const QString& windowId) const override
    {
        const QString screenId = m_windowScreen.value(windowId);
        const auto state = m_states.value(screenId);
        return state && state->m_windows.contains(windowId);
    }

    QString heldScreenForWindow(const QString& windowId) const override
    {
        const QString screenId = m_windowScreen.value(windowId);
        return isActiveOnScreen(screenId) ? screenId : QString();
    }

    QString screenForTrackedWindow(const QString& windowId) const override
    {
        return m_windowScreen.value(windowId);
    }

    bool isWindowFloating(const QString& windowId) const override
    {
        const auto state = m_states.value(m_windowScreen.value(windowId));
        return state && state->m_floats.contains(windowId);
    }

    QStringList floatingWindows() const override
    {
        QStringList result;
        for (const auto& state : m_states) {
            if (state) {
                result += state->m_floats;
            }
        }
        return result;
    }

    using PlacementEngineBase::managedWindowOrder;
    QStringList managedWindowOrder(const QString& screenId) const override
    {
        const auto state = m_states.value(screenId);
        return state ? state->m_windows : QStringList{};
    }

    QString managedFocusedWindow(const QString& screenId) const override
    {
        const auto state = m_states.value(screenId);
        return state ? state->m_focused : QString();
    }

    void toggleWindowFloat(const QString& windowId, const QString& screenId) override
    {
        setWindowFloat(windowId, !isWindowFloating(windowId), screenId);
    }

    void setWindowFloat(const QString& windowId, bool floating, const QString& screenId) override
    {
        const QString resolved = screenId.isEmpty() ? m_windowScreen.value(windowId) : screenId;
        auto state = m_states.value(resolved);
        if (!state) {
            return;
        }
        if (floating) {
            state->m_windows.removeAll(windowId);
            if (!state->m_floats.contains(windowId)) {
                state->m_floats.append(windowId);
            }
        } else {
            state->m_floats.removeAll(windowId);
            if (!state->m_windows.contains(windowId)) {
                state->m_windows.append(windowId);
            }
        }
        Q_EMIT windowFloatingChanged(windowId, floating, resolved);
        Q_EMIT placementChanged(resolved);
    }

    void focusInDirection(const QString&, const PhosphorEngine::NavigationContext&) override
    {
    }
    void moveFocusedInDirection(const QString&, const PhosphorEngine::NavigationContext&) override
    {
    }
    void swapFocusedInDirection(const QString&, const PhosphorEngine::NavigationContext&) override
    {
    }
    void moveFocusedToPosition(int, const PhosphorEngine::NavigationContext&) override
    {
    }
    void rotateWindows(bool, const PhosphorEngine::NavigationContext&) override
    {
    }
    void reapplyLayout(const PhosphorEngine::NavigationContext&) override
    {
    }
    void snapAllWindows(const PhosphorEngine::NavigationContext&) override
    {
    }
    void cycleFocus(bool, const PhosphorEngine::NavigationContext& ctx) override
    {
        invokeModeAction(QStringLiteral("cycleTop"), {{QStringLiteral("screenId"), ctx.screenId}});
    }
    void pushToEmptyZone(const PhosphorEngine::NavigationContext&) override
    {
    }
    void restoreFocusedWindow(const PhosphorEngine::NavigationContext&) override
    {
    }
    void toggleFocusedFloat(const PhosphorEngine::NavigationContext& ctx) override
    {
        toggleWindowFloat(ctx.windowId, ctx.screenId);
    }
    void saveState() override
    {
    }
    void loadState() override
    {
    }

    PhosphorEngine::IPlacementState* stateForScreen(const QString& screenId) override
    {
        auto it = m_states.find(screenId);
        return it != m_states.end() ? it.value().get() : nullptr;
    }

    const PhosphorEngine::IPlacementState* stateForScreen(const QString& screenId) const override
    {
        const auto it = m_states.constFind(screenId);
        return it != m_states.cend() ? it.value().get() : nullptr;
    }

    QList<PhosphorEngine::PlacementModePreset> availablePresets(const QString&) const override
    {
        PhosphorEngine::PlacementModePreset focus;
        focus.id = QStringLiteral("monocle:focus");
        focus.name = QStringLiteral("Focus");
        focus.description = QStringLiteral("Single focused window");
        focus.icon = QStringLiteral("view-fullscreen");

        PhosphorEngine::PlacementModePreset stack;
        stack.id = QStringLiteral("monocle:stack");
        stack.name = QStringLiteral("Stack");
        stack.description = QStringLiteral("Tabbed monocle stack");
        stack.icon = QStringLiteral("view-list-details");

        return {focus, stack};
    }

    bool applyPreset(const QString& screenId, const QString& presetId, bool) override
    {
        const auto parsed = parseLayoutId(presetId);
        if (!parsed || (*parsed != QLatin1StringView("focus") && *parsed != QLatin1StringView("stack"))) {
            return false;
        }
        m_presetByScreen.insert(screenId, *parsed);
        Q_EMIT placementChanged(screenId);
        return true;
    }

    QVariantMap queryModeState(const QString& screenId) const override
    {
        QVariantMap map = PlacementEngineBase::queryModeState(screenId);
        const auto state = m_states.value(screenId);
        map.insert(QStringLiteral("preset"), m_presetByScreen.value(screenId, QStringLiteral("focus")));
        map.insert(QStringLiteral("focusedWindow"), state ? state->m_focused : QString());
        map.insert(QStringLiteral("windowCount"), state ? state->m_windows.size() : 0);
        map.insert(QStringLiteral("windows"), state ? state->m_windows : QStringList{});
        return map;
    }

    QVariantMap invokeModeAction(const QString& actionId, const QVariantMap& params) override
    {
        const QString screenId = params.value(QStringLiteral("screenId")).toString();
        if (actionId == QLatin1StringView("cycleTop")) {
            auto state = m_states.value(screenId);
            if (!state || state->m_windows.isEmpty()) {
                return {{QStringLiteral("handled"), true},
                        {QStringLiteral("focused"), QString()},
                        {QStringLiteral("windowCount"), 0}};
            }
            const int idx = state->m_windows.indexOf(state->m_focused);
            const int nextIdx = (idx + 1) % state->m_windows.size();
            state->m_focused = state->m_windows.at(nextIdx);
            Q_EMIT activateWindowRequested(state->m_focused);
            Q_EMIT placementChanged(screenId);
            return {{QStringLiteral("handled"), true},
                    {QStringLiteral("focused"), state->m_focused},
                    {QStringLiteral("windowCount"), state->m_windows.size()}};
        }
        if (actionId == QLatin1StringView("setPreset")) {
            const QString preset = params.value(QStringLiteral("preset")).toString();
            if (preset != QLatin1StringView("focus") && preset != QLatin1StringView("stack")) {
                return {{QStringLiteral("handled"), false},
                        {QStringLiteral("error"), QStringLiteral("INVALID_ARG")},
                        {QStringLiteral("reason"), QStringLiteral("invalid_argument")}};
            }
            m_presetByScreen.insert(screenId, preset);
            Q_EMIT placementChanged(screenId);
            return {{QStringLiteral("handled"), true}, {QStringLiteral("preset"), preset}};
        }
        if (actionId == QLatin1StringView("failStructured")) {
            QVariantMap result{{QStringLiteral("handled"), false}};
            if (params.contains(QStringLiteral("error"))) {
                result.insert(QStringLiteral("error"), params.value(QStringLiteral("error")).toString());
            }
            if (params.contains(QStringLiteral("reason"))) {
                result.insert(QStringLiteral("reason"), params.value(QStringLiteral("reason")).toString());
            }
            if (params.contains(QStringLiteral("message"))) {
                result.insert(QStringLiteral("message"), params.value(QStringLiteral("message")).toString());
            }
            return result;
        }
        return {{QStringLiteral("handled"), false}};
    }

private:
    QSet<QString> m_activeScreens;
    QHash<QString, std::shared_ptr<MonocleFixtureState>> m_states;
    QHash<QString, QString> m_windowScreen;
    QHash<QString, QString> m_presetByScreen;
};

} // namespace

MonocleFixturePlugin::MonocleFixturePlugin(QObject* parent)
    : QObject(parent)
{
}

PhosphorEngine::PlacementModeDescriptor MonocleFixturePlugin::descriptor() const
{
    PhosphorEngine::PlacementModeDescriptor desc;
    desc.id = QStringLiteral("monocle");
    desc.apiVersion = PhosphorEngine::PlacementModeDescriptor::CurrentApiVersion;
    desc.name = QStringLiteral("Monocle");
    desc.description = QStringLiteral("Out-of-tree fixture mode showing one focused window at a time");
    desc.icon = QStringLiteral("view-fullscreen");
    desc.order = 40;
    desc.layoutIdPrefix = QStringLiteral("monocle:");
    desc.supportsLayouts = true;
    desc.layoutSupport = PhosphorEngine::LayoutSupport::Placement;
    desc.dragModel = PhosphorEngine::PlacementModeDragModel::EngineBypass;
    desc.optionalHostCapabilities = {QStringLiteral("overview")};
    desc.settingsModuleId = QStringLiteral("placement");
    desc.defaultEnabled = true;
    desc.fallbackEligible = false;
    desc.shortcutScope = QStringLiteral("monocle");
    desc.overviewActions = {
        PhosphorEngine::PlacementModeOverviewAction{
            .id = QStringLiteral("cycleTop"),
            .icon = QStringLiteral("go-next"),
            .label = QStringLiteral("Cycle Top Window"),
        },
    };
    return desc;
}

void MonocleFixturePlugin::registerRuleActions(PhosphorRules::ActionRegistry& registry) const
{
    if (registry.isRegistered(QStringLiteral("monocle.pinTop"))) {
        return;
    }
    PhosphorRules::ActionDescriptor action;
    action.type = QStringLiteral("monocle.pinTop");
    action.domain = PhosphorRules::ActionDomain::Window;
    action.slotFor = [](const QJsonObject&) {
        return QStringLiteral("monocle.pinTop");
    };
    registry.registerAction(action);
}

void MonocleFixturePlugin::registerShortcuts(PhosphorEngine::ShortcutCatalogBuilder& builder) const
{
    builder.addShortcut(PhosphorEngine::PlacementModeShortcutSpec{
        .id = QStringLiteral("monocle_cycle"),
        .label = QStringLiteral("Cycle Monocle Window"),
        .category = QStringLiteral("Monocle"),
        .modeScope = QStringLiteral("monocle"),
        .description = QStringLiteral("Cycle the top window in monocle mode"),
        .defaultSequence = QStringLiteral("Meta+Shift+M"),
        .actionId = QStringLiteral("cycleTop"),
    });
}

std::unique_ptr<PhosphorEngine::PlacementEngineBase>
MonocleFixturePlugin::createEngine(const PhosphorEngine::PlacementModeServices&, QObject* parent) const
{
    return std::make_unique<MonocleFixtureEngine>(parent);
}

#include "monocle_fixture_plugin.moc"
