// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QFlags>
#include <QHash>
#include <QPoint>
#include <QRect>
#include <QString>
#include <QVector>

#include <cstdint>

namespace PhosphorEngine {

/// Bitmask of window edges dragged during an interactive resize session.
/// At most one horizontal edge (Left or Right) and one vertical edge
/// (Top or Bottom) may participate in a resize; opposite edges on the same
/// axis describe a translation rather than a resize.
enum class ResizeEdge : uint8_t {
    None = 0,
    Left = 1u << 0,
    Right = 1u << 1,
    Top = 1u << 2,
    Bottom = 1u << 3,
};

Q_DECLARE_FLAGS(ResizeEdges, ResizeEdge)

/// Tag stamped onto ResizeSessionHandle by a router (such as WindowTracker)
/// so update/commit/cancel dispatch via a flat switch without map lookups.
enum class ResizeEngineTag : uint8_t {
    EngineLocal = 0,
    Autotile = 1,
    Scroll = 2,
    Snap = 3,
};

/// Generational handle identifying an active interactive resize session.
/// generation == 0 is the invalid sentinel; closing a session bumps the
/// slot's generation so stale handles are rejected in O(1).
struct ResizeSessionHandle
{
    uint32_t index = 0;
    uint32_t generation = 0;
    uint8_t engineTag = 0;

    constexpr bool isValid() const noexcept
    {
        return generation != 0;
    }

    constexpr ResizeEngineTag tag() const noexcept
    {
        return static_cast<ResizeEngineTag>(engineTag);
    }

    constexpr bool operator==(const ResizeSessionHandle& other) const noexcept = default;
};

/// Single window's proposed frame geometry within a LayoutProposal.
struct WindowFrameProposal
{
    QString windowId;
    QRect geometry;

    bool operator==(const WindowFrameProposal& other) const noexcept = default;
};

/// Pure layout result returned by IPlacementEngine::updateInteractiveResize.
/// Holds the flat array of proposed window geometries for one compositor
/// transaction frame without mutating any engine state.
struct LayoutProposal
{
    QVector<WindowFrameProposal> frames;
    bool valid = false;

    bool isEmpty() const noexcept
    {
        return frames.isEmpty();
    }

    QRect frameFor(const QString& windowId) const
    {
        for (const WindowFrameProposal& entry : frames) {
            if (entry.windowId == windowId) {
                return entry.geometry;
            }
        }
        return {};
    }
};

} // namespace PhosphorEngine

Q_DECLARE_OPERATORS_FOR_FLAGS(PhosphorEngine::ResizeEdges)
