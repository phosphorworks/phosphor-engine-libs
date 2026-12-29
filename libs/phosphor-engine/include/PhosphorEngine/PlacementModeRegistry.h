// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengine_export.h"

#include <PhosphorEngine/IPlacementModePlugin.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/PlacementModeDescriptor.h>
#include <PhosphorEngine/PlacementModeServices.h>

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>
#include <vector>

namespace PhosphorRules {
class ActionRegistry;
} // namespace PhosphorRules

namespace PhosphorEngine {

/// Deterministic registry of placement mode plugins and their runtime engines.
///
/// Plugins are ordered strictly by (descriptor.order, descriptor.id). Invalid
/// or duplicate ModeIds are rejected with a warning. Instantiated engines are
/// owned by the registry and destroyed in reverse (order, id) sorted order on
/// clearEngines() or destruction.
class PHOSPHORENGINE_EXPORT PlacementModeRegistry : public QObject
{
    Q_OBJECT

public:
    explicit PlacementModeRegistry(QObject* parent = nullptr);
    ~PlacementModeRegistry() override;
    Q_DISABLE_COPY_MOVE(PlacementModeRegistry)

    /// Register a mode plugin (transferring unique ownership). Rejects null
    /// plugins, invalid descriptors, and duplicate ModeIds with a warning.
    bool registerPlugin(std::unique_ptr<IPlacementModePlugin> plugin);

    /// Register a mode plugin with shared ownership so a host may reuse plugin
    /// instances across stop/init cycles.
    bool registerSharedPlugin(std::shared_ptr<IPlacementModePlugin> plugin);

    /// Remove a registered mode plugin and destroy its instantiated engine.
    bool unregisterPlugin(const QString& modeId);

    /// Look up a registered plugin by canonical ModeId.
    [[nodiscard]] const IPlacementModePlugin* plugin(const QString& modeId) const;

    /// All registered plugins ordered by (descriptor.order, descriptor.id).
    [[nodiscard]] QList<const IPlacementModePlugin*> plugins() const;

    /// Canonical ModeIds ordered by (descriptor.order, descriptor.id).
    [[nodiscard]] QStringList modeIds() const;

    /// Descriptors ordered by (descriptor.order, descriptor.id).
    [[nodiscard]] QList<PlacementModeDescriptor> descriptors() const;

    /// Descriptor for @p modeId, or std::nullopt when not registered.
    [[nodiscard]] std::optional<PlacementModeDescriptor> descriptor(const QString& modeId) const;

    [[nodiscard]] bool contains(const QString& modeId) const;
    [[nodiscard]] int count() const noexcept;
    [[nodiscard]] bool isEmpty() const noexcept;

    /// First registered mode marked fallbackEligible in (order, id) order, or
    /// empty when no fallback-eligible mode is registered.
    [[nodiscard]] QString fallbackModeId() const;

    /// Instantiate engines for every registered plugin that does not yet have
    /// one. Passes a copy of @p services with modeRegistry set to this registry
    /// when null. Returns true if every registered plugin produced an engine.
    bool instantiateEngines(const PlacementModeServices& services);

    /// Instantiate the engine for @p modeId if not already created. Returns the
    /// engine pointer or nullptr on failure.
    PlacementEngineBase* instantiateEngine(const QString& modeId, const PlacementModeServices& services);

    /// Destroy all instantiated engines in reverse order while keeping plugins
    /// registered.
    void clearEngines();

    /// Instantiated engine for @p modeId, or nullptr when absent or not built.
    [[nodiscard]] PlacementEngineBase* engine(const QString& modeId) const;

    /// All instantiated engines ordered by (descriptor.order, descriptor.id).
    [[nodiscard]] QList<PlacementEngineBase*> engines() const;

    /// Instantiated non-fallback engines ordered by (descriptor.order, descriptor.id).
    [[nodiscard]] QList<PlacementEngineBase*> nonFallbackEngines() const;

    /// Active engine currently owning @p screenId. Non-fallback engines are
    /// checked first in (order, id) order, followed by fallback-eligible
    /// engines. Returns nullptr when no engine is active on @p screenId.
    [[nodiscard]] PlacementEngineBase* activeEngineForScreen(const QString& screenId) const;

    /// Canonical ModeId of activeEngineForScreen(screenId), or empty when none.
    [[nodiscard]] QString activeModeIdForScreen(const QString& screenId) const;

    /// Resolve which registered mode owns @p layoutId.
    /// Matches non-empty layoutIdPrefix values (longest prefix first), asks
    /// engines via parseLayoutId(), then falls back to an empty-prefix mode.
    [[nodiscard]] QString modeIdForLayoutId(const QString& layoutId) const;

    /// Overview actions declared by @p modeId, or empty when unregistered.
    [[nodiscard]] QList<PlacementModeOverviewAction> overviewActionsForMode(const QString& modeId) const;

    /// Shortcut scope declared by @p modeId, or empty when unregistered.
    [[nodiscard]] QString shortcutScopeForMode(const QString& modeId) const;

    /// Invoke registerRuleActions() on every registered plugin in order.
    void registerAllRuleActions(PhosphorRules::ActionRegistry& registry) const;

    /// Collect shortcut specifications from every registered plugin in order.
    [[nodiscard]] QList<PlacementModeShortcutSpec> collectShortcuts() const;

Q_SIGNALS:
    void pluginRegistered(const QString& modeId);
    void pluginUnregistered(const QString& modeId);
    void engineInstantiated(const QString& modeId);
    void engineDestroyed(const QString& modeId);
    void registryChanged();

private:
    struct Entry
    {
        PlacementModeDescriptor descriptor;
        std::shared_ptr<IPlacementModePlugin> plugin;
        std::unique_ptr<PlacementEngineBase> engine;
    };

    const Entry* findEntry(const QString& modeId) const;
    Entry* findEntry(const QString& modeId);
    void sortEntries();

    std::vector<Entry> m_entries;
};

} // namespace PhosphorEngine
