// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/IPlacementEngine.h>
#include <PhosphorZones/AssignmentEntry.h>
#include "phosphorengineruntime_export.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <QStringView>

namespace PhosphorEngine {
class PlacementModeRegistry;
}

namespace PhosphorZones {
class LayoutRegistry;
}

namespace PhosphorEngineRuntime {

/**
 * @brief Single source of truth for which placement mode and engine own a screen.
 *
 * Consults live engines in PlacementModeRegistry first, then falls back to the
 * layout registry assignment cascade. Inactive non-fallback modes downgrade to
 * the registry fallback mode, or empty when none is registered.
 */
class PHOSPHORENGINERUNTIME_EXPORT ScreenModeRouter
{
public:
    /// Construct over a PlacementModeRegistry and LayoutRegistry. Neither
    /// pointer is owned and both must outlive the router.
    ScreenModeRouter(PhosphorZones::LayoutRegistry* layoutManager,
                     const PhosphorEngine::PlacementModeRegistry* modeRegistry);

    /// Legacy constructor kept for standalone tests that supply explicit engine
    /// pointers without a PlacementModeRegistry.
    ScreenModeRouter(PhosphorZones::LayoutRegistry* layoutManager, PhosphorEngine::IPlacementEngine* snapEngine,
                     PhosphorEngine::IPlacementEngine* autotileEngine, PhosphorEngine::IPlacementEngine* scrollEngine);

    /// Canonical ModeId currently active on @p screenId, or empty when no mode
    /// owns the screen (floating fallback).
    QString modeIdFor(const QString& screenId) const;

    /// Legacy enum mode for @p screenId. Built-in modes map directly. Unknown
    /// or empty mode ids map to Snapping for backward compatibility.
    PhosphorZones::AssignmentEntry::Mode modeFor(const QString& screenId) const;

    /// The engine that owns placement on @p screenId, or nullptr when no mode
    /// owns the screen or the resolved mode has no instantiated engine.
    PhosphorEngine::IPlacementEngine* engineFor(const QString& screenId) const;

    /// True when @p screenId currently resolves to @p modeId.
    bool isMode(const QString& screenId, QStringView modeId) const;

    /// Convenience predicates for built-in modes.
    bool isSnapMode(const QString& screenId) const;
    bool isAutotileMode(const QString& screenId) const;
    bool isScrollingMode(const QString& screenId) const;

    /// Split a list of screen ids into per-ModeId buckets, preserving input
    /// order within each bucket.
    QHash<QString, QStringList> partitionByModeId(const QStringList& screenIds) const;

    /// Legacy 3-bucket partition kept for existing callers.
    struct Partitioned
    {
        QStringList snap;
        QStringList autotile;
        QStringList scrolling;
    };
    Partitioned partitionByMode(const QStringList& screenIds) const;

private:
    QString fallbackModeId() const;

    PhosphorZones::LayoutRegistry* m_layoutManager = nullptr;
    const PhosphorEngine::PlacementModeRegistry* m_modeRegistry = nullptr;
    PhosphorEngine::IPlacementEngine* m_snapEngine = nullptr;
    PhosphorEngine::IPlacementEngine* m_autotileEngine = nullptr;
    PhosphorEngine::IPlacementEngine* m_scrollEngine = nullptr;
};

} // namespace PhosphorEngineRuntime
