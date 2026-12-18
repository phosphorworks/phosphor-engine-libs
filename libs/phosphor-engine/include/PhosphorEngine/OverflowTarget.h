// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengine_export.h"

#include <QList>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QVector>

namespace PhosphorEngine {

/// Overflow move policy for snapping layouts (Zones mode).
/// Numeric values align with AutotileOverflowBehavior so shared target logic
/// and settings serialization use the same move tokens (2..4).
enum class SnappingOverflowBehavior {
    Leave = 0,
    NextScreen = 2,
    NextDesktop = 3,
    NextScreenThenDesktop = 4
};

/// Move policy evaluated by resolveOverflowTarget().
enum class OverflowMoveMode {
    None = 0,
    NextScreen = 2,
    NextDesktop = 3,
    NextScreenThenDesktop = 4
};

/// Placement mode of a source or candidate surface.
enum class OverflowSurfaceMode {
    Autotile = 0,
    Snapping = 1,
    Scrolling = 2
};

/// One screen entry for geometric ordering (left to right, top to bottom, then name).
struct ScreenGeometryEntry
{
    QString screenId;
    QRect geometry;
    QString name;
};

/// Shared geometric screen comparator: left to right (x), top to bottom (y), then name, then screenId.
PHOSPHORENGINE_EXPORT bool screenGeometryLess(const ScreenGeometryEntry& a, const ScreenGeometryEntry& b);

/// Sort screens in geometric order and return their screen IDs.
PHOSPHORENGINE_EXPORT QStringList orderScreensGeometrically(QVector<ScreenGeometryEntry> entries);

/// Return other screens starting after @p sourceScreenId, wrapping around and stopping before it.
PHOSPHORENGINE_EXPORT QStringList wrappedScreensAfter(const QStringList& orderedScreens, const QString& sourceScreenId);

/// Return other 1-based desktops starting after @p sourceDesktop, wrapping around and stopping before it.
PHOSPHORENGINE_EXPORT QList<int> wrappedDesktopsAfter(const QList<int>& orderedDesktops, int sourceDesktop);

/// One candidate (screen, desktop, activity) surface evaluated for overflow placement.
struct OverflowCandidate
{
    QString screenId;
    int desktop = 0;
    QString activity;
    OverflowSurfaceMode mode = OverflowSurfaceMode::Autotile;
    bool hasRoom = false;
    bool excluded = false;
};

/// Plain-data input to resolveOverflowTarget().
struct OverflowQuery
{
    QString sourceScreenId;
    int sourceDesktop = 0;
    QString sourceActivity;
    OverflowSurfaceMode sourceMode = OverflowSurfaceMode::Autotile;
    OverflowMoveMode behavior = OverflowMoveMode::None;

    bool sticky = false;
    bool multiDesktop = false;
    bool transient = false;
    bool fullscreen = false;
    bool ruleRouted = false;
    bool restored = false;
    bool alreadyMoved = false;

    /// Other screens on their current desktop, in search order.
    QVector<OverflowCandidate> screenCandidates;
    /// Other desktops of the source screen, in search order.
    QVector<OverflowCandidate> desktopCandidates;
};

/// Result of resolveOverflowTarget(): either Float/Leave (shouldMove == false) or Move to a target.
struct OverflowDecision
{
    bool shouldMove = false;
    QString targetScreenId;
    int targetDesktop = 0;
    bool isDesktopMove = false;
};

/// Pure plain-data overflow target resolver.
/// Returns a Move decision for the first eligible candidate, or shouldMove == false to float/leave.
PHOSPHORENGINE_EXPORT OverflowDecision resolveOverflowTarget(const OverflowQuery& query);

} // namespace PhosphorEngine
