// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "capability_fixture_plugin.h"

#include <PhosphorEngine/IPlacementState.h>
#include <PhosphorEngine/PlacementEngineBase.h>

namespace {

class CapabilityFixtureEngine final : public PhosphorEngine::PlacementEngineBase
{
    Q_OBJECT
public:
    explicit CapabilityFixtureEngine(QObject* parent = nullptr)
        : PlacementEngineBase(parent)
    {
    }

    QString engineId() const override
    {
        return QStringLiteral("capability-demo");
    }

    QString modeId() const override
    {
        return QStringLiteral("capability-demo");
    }

    bool isEnabled() const noexcept override
    {
        return !m_screens.isEmpty();
    }

    bool isMasterEnabled() const override
    {
        return true;
    }

    bool isActiveOnScreen(const QString& screenId) const override
    {
        return m_screens.contains(screenId);
    }

    QSet<QString> activeScreens() const override
    {
        return m_screens;
    }

    void setActiveScreens(const QSet<QString>& screenIds) override
    {
        m_screens = screenIds;
    }

    bool shouldClaimContext(const PhosphorEngine::ContextClaimQuery& query) const override
    {
        return !query.contextDisabled && query.assignedModeId == QLatin1StringView("capability-demo");
    }

    void windowOpened(const QString&, const QString&, int, int) override
    {
    }
    void windowClosed(const QString&) override
    {
    }
    void windowFocused(const QString&, const QString&) override
    {
    }
    bool isWindowTracked(const QString&) const override
    {
        return false;
    }
    bool isWindowTiled(const QString&) const override
    {
        return false;
    }
    QString heldScreenForWindow(const QString&) const override
    {
        return {};
    }
    QString screenForTrackedWindow(const QString&) const override
    {
        return {};
    }
    void toggleWindowFloat(const QString&, const QString&) override
    {
    }
    void setWindowFloat(const QString&, bool, const QString&) override
    {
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
    void cycleFocus(bool, const PhosphorEngine::NavigationContext&) override
    {
    }
    void pushToEmptyZone(const PhosphorEngine::NavigationContext&) override
    {
    }
    void restoreFocusedWindow(const PhosphorEngine::NavigationContext&) override
    {
    }
    void toggleFocusedFloat(const PhosphorEngine::NavigationContext&) override
    {
    }
    void saveState() override
    {
    }
    void loadState() override
    {
    }
    PhosphorEngine::IPlacementState* stateForScreen(const QString&) override
    {
        return nullptr;
    }
    const PhosphorEngine::IPlacementState* stateForScreen(const QString&) const override
    {
        return nullptr;
    }

private:
    QSet<QString> m_screens;
};

} // namespace

CapabilityFixturePlugin::CapabilityFixturePlugin(QObject* parent)
    : QObject(parent)
{
}

PhosphorEngine::PlacementModeDescriptor CapabilityFixturePlugin::descriptor() const
{
    PhosphorEngine::PlacementModeDescriptor desc;
    desc.id = QStringLiteral("capability-demo");
    desc.apiVersion = PhosphorEngine::PlacementModeDescriptor::CurrentApiVersion;
    desc.name = QStringLiteral("Capability Gated Fixture");
    desc.description = QStringLiteral("Fixture plugin requiring an optional host capability");
    desc.icon = QStringLiteral("preferences-system");
    desc.order = 50;
    desc.layoutIdPrefix = QStringLiteral("capability-demo:");
    desc.supportsLayouts = false;
    desc.layoutSupport = PhosphorEngine::LayoutSupport::None;
    desc.dragModel = PhosphorEngine::PlacementModeDragModel::Passthrough;
    desc.requiresHostCapabilities = {QStringLiteral("experimental-cap")};
    desc.defaultEnabled = true;
    desc.fallbackEligible = false;
    desc.shortcutScope = QStringLiteral("capability-demo");
    return desc;
}

std::unique_ptr<PhosphorEngine::PlacementEngineBase>
CapabilityFixturePlugin::createEngine(const PhosphorEngine::PlacementModeServices&, QObject* parent) const
{
    return std::make_unique<CapabilityFixtureEngine>(parent);
}

#include "capability_fixture_plugin.moc"
