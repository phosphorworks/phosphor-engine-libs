// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/PlacementModeRegistry.h>

#include <PhosphorLayoutApi/LayoutId.h>

#include <QLoggingCategory>
#include <QPointer>

#include <algorithm>
#include <ranges>

namespace PhosphorEngine {

namespace {

Q_LOGGING_CATEGORY(lcPlacementModeRegistry, "phosphor.engine.moderegistry", QtWarningMsg)

} // namespace

PlacementModeRegistry::PlacementModeRegistry(QObject* parent)
    : QObject(parent)
{
}

PlacementModeRegistry::~PlacementModeRegistry()
{
    clearEngines();
}

bool PlacementModeRegistry::registerPlugin(std::unique_ptr<IPlacementModePlugin> plugin)
{
    return registerSharedPlugin(std::shared_ptr<IPlacementModePlugin>(std::move(plugin)));
}

bool PlacementModeRegistry::registerSharedPlugin(std::shared_ptr<IPlacementModePlugin> plugin)
{
    if (!plugin) {
        qCWarning(lcPlacementModeRegistry) << "Refusing null placement mode plugin";
        return false;
    }

    const PlacementModeDescriptor desc = plugin->descriptor();
    if (!PhosphorLayout::ModeId::isValid(desc.id)) {
        qCWarning(lcPlacementModeRegistry) << "Refusing placement mode plugin with invalid ModeId:" << desc.id;
        return false;
    }
    if (desc.apiVersion != PlacementModeDescriptor::CurrentApiVersion) {
        qCWarning(lcPlacementModeRegistry)
            << "Refusing placement mode plugin" << desc.id << "with unsupported apiVersion:" << desc.apiVersion
            << "(expected" << PlacementModeDescriptor::CurrentApiVersion << ")";
        return false;
    }
    if (desc.name.isEmpty()) {
        qCWarning(lcPlacementModeRegistry) << "Refusing placement mode plugin" << desc.id << "with empty name";
        return false;
    }
    if (findEntry(desc.id) != nullptr) {
        qCWarning(lcPlacementModeRegistry) << "Refusing duplicate placement mode plugin:" << desc.id;
        return false;
    }

    m_entries.push_back(Entry{
        .descriptor = desc,
        .plugin = std::move(plugin),
        .engine = nullptr,
    });
    sortEntries();

    Q_EMIT pluginRegistered(desc.id);
    Q_EMIT registryChanged();
    return true;
}

bool PlacementModeRegistry::unregisterPlugin(const QString& modeId)
{
    const auto it = std::ranges::find_if(m_entries, [&modeId](const Entry& entry) {
        return entry.descriptor.id == modeId;
    });
    if (it == m_entries.end()) {
        return false;
    }

    const QString removedId = it->descriptor.id;
    Entry removed = std::move(*it);
    m_entries.erase(it);

    const bool hadEngine = (removed.engine != nullptr);
    removed.engine.reset();
    removed.plugin.reset();

    if (hadEngine) {
        Q_EMIT engineDestroyed(removedId);
    }
    Q_EMIT pluginUnregistered(removedId);
    Q_EMIT registryChanged();
    return true;
}

const IPlacementModePlugin* PlacementModeRegistry::plugin(const QString& modeId) const
{
    const Entry* entry = findEntry(modeId);
    return entry ? entry->plugin.get() : nullptr;
}

QList<const IPlacementModePlugin*> PlacementModeRegistry::plugins() const
{
    QList<const IPlacementModePlugin*> result;
    result.reserve(static_cast<qsizetype>(m_entries.size()));
    for (const Entry& entry : m_entries) {
        result.append(entry.plugin.get());
    }
    return result;
}

QStringList PlacementModeRegistry::modeIds() const
{
    QStringList result;
    result.reserve(static_cast<qsizetype>(m_entries.size()));
    for (const Entry& entry : m_entries) {
        result.append(entry.descriptor.id);
    }
    return result;
}

QList<PlacementModeDescriptor> PlacementModeRegistry::descriptors() const
{
    QList<PlacementModeDescriptor> result;
    result.reserve(static_cast<qsizetype>(m_entries.size()));
    for (const Entry& entry : m_entries) {
        result.append(entry.descriptor);
    }
    return result;
}

std::optional<PlacementModeDescriptor> PlacementModeRegistry::descriptor(const QString& modeId) const
{
    const Entry* entry = findEntry(modeId);
    if (!entry) {
        return std::nullopt;
    }
    return entry->descriptor;
}

bool PlacementModeRegistry::contains(const QString& modeId) const
{
    return findEntry(modeId) != nullptr;
}

int PlacementModeRegistry::count() const noexcept
{
    return static_cast<int>(m_entries.size());
}

bool PlacementModeRegistry::isEmpty() const noexcept
{
    return m_entries.empty();
}

QString PlacementModeRegistry::fallbackModeId() const
{
    for (const Entry& entry : m_entries) {
        if (entry.descriptor.fallbackEligible) {
            return entry.descriptor.id;
        }
    }
    return {};
}

bool PlacementModeRegistry::instantiateEngines(const PlacementModeServices& services)
{
    bool allOk = true;
    const QStringList ids = modeIds();
    for (const QString& id : ids) {
        const Entry* entry = findEntry(id);
        if (!entry || entry->engine) {
            continue;
        }
        if (!instantiateEngine(id, services)) {
            allOk = false;
        }
    }
    return allOk;
}

PlacementEngineBase* PlacementModeRegistry::instantiateEngine(const QString& modeId,
                                                              const PlacementModeServices& services)
{
    Entry* entry = findEntry(modeId);
    if (!entry || !entry->plugin) {
        return nullptr;
    }
    if (entry->engine) {
        return entry->engine.get();
    }

    const std::shared_ptr<IPlacementModePlugin> plugin = entry->plugin;

    PlacementModeServices effectiveServices = services;
    if (!effectiveServices.modeRegistry) {
        effectiveServices.modeRegistry = this;
    }

    std::unique_ptr<PlacementEngineBase> created = plugin->createEngine(effectiveServices, nullptr);
    if (!created) {
        qCWarning(lcPlacementModeRegistry) << "Placement mode plugin" << modeId << "returned null engine";
        return nullptr;
    }
    if (created->parent() != nullptr) {
        created->setParent(nullptr);
    }
    if (created->modeId() != modeId) {
        qCWarning(lcPlacementModeRegistry)
            << "Placement mode plugin" << modeId << "created engine with mismatched modeId:" << created->modeId();
        return nullptr;
    }

    entry = findEntry(modeId);
    if (!entry) {
        qCWarning(lcPlacementModeRegistry)
            << "Placement mode plugin" << modeId << "was unregistered during createEngine()";
        return nullptr;
    }
    if (entry->engine) {
        return entry->engine.get();
    }

    const QPointer<PlacementEngineBase> enginePtr(created.get());
    entry->engine = std::move(created);
    Q_EMIT engineInstantiated(modeId);
    return enginePtr.data();
}

void PlacementModeRegistry::clearEngines()
{
    const QStringList ids = modeIds();
    for (qsizetype i = ids.size() - 1; i >= 0; --i) {
        const QString& id = ids.at(i);
        Entry* entry = findEntry(id);
        if (!entry || !entry->engine) {
            continue;
        }
        std::unique_ptr<PlacementEngineBase> owned = std::move(entry->engine);
        owned.reset();
        Q_EMIT engineDestroyed(id);
    }
}

PlacementEngineBase* PlacementModeRegistry::engine(const QString& modeId) const
{
    const Entry* entry = findEntry(modeId);
    return entry ? entry->engine.get() : nullptr;
}

QList<PlacementEngineBase*> PlacementModeRegistry::engines() const
{
    QList<PlacementEngineBase*> result;
    result.reserve(static_cast<qsizetype>(m_entries.size()));
    for (const Entry& entry : m_entries) {
        if (entry.engine) {
            result.append(entry.engine.get());
        }
    }
    return result;
}

QList<PlacementEngineBase*> PlacementModeRegistry::nonFallbackEngines() const
{
    QList<PlacementEngineBase*> result;
    result.reserve(static_cast<qsizetype>(m_entries.size()));
    for (const Entry& entry : m_entries) {
        if (entry.engine && !entry.descriptor.fallbackEligible) {
            result.append(entry.engine.get());
        }
    }
    return result;
}

PlacementEngineBase* PlacementModeRegistry::activeEngineForScreen(const QString& screenId) const
{
    if (screenId.isEmpty()) {
        return nullptr;
    }

    for (const Entry& entry : m_entries) {
        if (!entry.descriptor.fallbackEligible && entry.engine && entry.engine->isActiveOnScreen(screenId)) {
            return entry.engine.get();
        }
    }
    for (const Entry& entry : m_entries) {
        if (entry.descriptor.fallbackEligible && entry.engine && entry.engine->isActiveOnScreen(screenId)) {
            return entry.engine.get();
        }
    }
    return nullptr;
}

QString PlacementModeRegistry::activeModeIdForScreen(const QString& screenId) const
{
    if (screenId.isEmpty()) {
        return {};
    }

    for (const Entry& entry : m_entries) {
        if (!entry.descriptor.fallbackEligible && entry.engine && entry.engine->isActiveOnScreen(screenId)) {
            return entry.descriptor.id;
        }
    }
    for (const Entry& entry : m_entries) {
        if (entry.descriptor.fallbackEligible && entry.engine && entry.engine->isActiveOnScreen(screenId)) {
            return entry.descriptor.id;
        }
    }
    return {};
}

QString PlacementModeRegistry::modeIdForLayoutId(const QString& layoutId) const
{
    if (layoutId.isEmpty()) {
        return {};
    }

    // Match explicit non-empty layoutIdPrefix values first, longest prefix wins.
    QString bestModeId;
    qsizetype bestPrefixLength = 0;
    for (const Entry& entry : m_entries) {
        const QString& prefix = entry.descriptor.layoutIdPrefix;
        if (!prefix.isEmpty() && layoutId.startsWith(prefix) && prefix.size() > bestPrefixLength) {
            bestPrefixLength = prefix.size();
            bestModeId = entry.descriptor.id;
        }
    }
    if (!bestModeId.isEmpty()) {
        return bestModeId;
    }

    // Ask instantiated non-fallback engines whether they parse the layout id.
    for (const Entry& entry : m_entries) {
        if (!entry.descriptor.fallbackEligible && entry.engine && entry.engine->parseLayoutId(layoutId).has_value()) {
            return entry.descriptor.id;
        }
    }

    // Ask instantiated fallback engines, or match a registered empty-prefix mode.
    for (const Entry& entry : m_entries) {
        if (entry.descriptor.fallbackEligible && entry.engine && entry.engine->parseLayoutId(layoutId).has_value()) {
            return entry.descriptor.id;
        }
    }
    const bool hasPrefix = PhosphorLayout::LayoutId::hasModePrefix(layoutId);
    const QStringView prefix = hasPrefix ? PhosphorLayout::LayoutId::prefixOfView(layoutId) : QStringView{};
    for (const Entry& entry : m_entries) {
        if (entry.descriptor.layoutIdPrefix.isEmpty() && entry.descriptor.supportsLayouts) {
            if (!hasPrefix || prefix == entry.descriptor.id) {
                return entry.descriptor.id;
            }
        }
    }
    return {};
}

QList<PlacementModeOverviewAction> PlacementModeRegistry::overviewActionsForMode(const QString& modeId) const
{
    const Entry* entry = findEntry(modeId);
    return entry ? entry->descriptor.overviewActions : QList<PlacementModeOverviewAction>{};
}

QString PlacementModeRegistry::shortcutScopeForMode(const QString& modeId) const
{
    const Entry* entry = findEntry(modeId);
    return entry ? entry->descriptor.shortcutScope : QString{};
}

void PlacementModeRegistry::registerAllRuleActions(PhosphorRules::ActionRegistry& registry) const
{
    for (const Entry& entry : m_entries) {
        if (entry.plugin) {
            entry.plugin->registerRuleActions(registry);
        }
    }
}

QList<PlacementModeShortcutSpec> PlacementModeRegistry::collectShortcuts() const
{
    ShortcutCatalogBuilder builder;
    for (const Entry& entry : m_entries) {
        if (entry.plugin) {
            entry.plugin->registerShortcuts(builder);
        }
    }
    return builder.shortcuts();
}

const PlacementModeRegistry::Entry* PlacementModeRegistry::findEntry(const QString& modeId) const
{
    const auto it = std::ranges::find_if(m_entries, [&modeId](const Entry& entry) {
        return entry.descriptor.id == modeId;
    });
    return it != m_entries.end() ? &(*it) : nullptr;
}

PlacementModeRegistry::Entry* PlacementModeRegistry::findEntry(const QString& modeId)
{
    const auto it = std::ranges::find_if(m_entries, [&modeId](const Entry& entry) {
        return entry.descriptor.id == modeId;
    });
    return it != m_entries.end() ? &(*it) : nullptr;
}

void PlacementModeRegistry::sortEntries()
{
    std::ranges::sort(m_entries, [](const Entry& a, const Entry& b) {
        if (a.descriptor.order != b.descriptor.order) {
            return a.descriptor.order < b.descriptor.order;
        }
        return a.descriptor.id < b.descriptor.id;
    });
}

} // namespace PhosphorEngine
