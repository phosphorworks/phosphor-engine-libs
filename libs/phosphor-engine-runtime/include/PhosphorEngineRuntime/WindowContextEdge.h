// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QSet>
#include <QString>

namespace PhosphorEngineRuntime::WindowContextEdge {

/// Classifies how one edit to a window's desktop or activity set changes visibility.
enum class Kind {
    Unclassifiable, ///< Previous set is unknown or no context is in view.
    StayedHidden, ///< Window stays outside the context in view.
    Departed, ///< Window leaves the context in view.
    Arrived, ///< Window enters the context in view.
    StayedInView, ///< Window stays inside the context in view.
};

/// Result of classifying one desktop or activity edit against the context in view.
struct Edge
{
    Kind kind = Kind::Unclassifiable;
    bool genuineMove = false; ///< True when two concrete sets share no member.
    bool leftAnId = false; ///< True when a concrete set dropped at least one member.
    bool becameEverywhere = false; ///< True when a concrete set became empty (all contexts).
    bool leftEverywhere = false; ///< True when an empty set became concrete.
    bool onlyInView = false; ///< True when the new set contains only the context in view.
};

/// Return true when @p set covers @p id. An empty set covers every context.
template<typename T>
inline bool covers(const QSet<T>& set, const T& id)
{
    return set.isEmpty() || set.contains(id);
}

/// Return true when @p previous and @p current are non-empty and disjoint.
template<typename T>
inline bool isGenuineMove(const QSet<T>& previous, const QSet<T>& current)
{
    return !previous.isEmpty() && !current.isEmpty() && !previous.intersects(current);
}

namespace detail {

template<typename T>
inline Edge classifyAxis(const QSet<T>& previous, bool hadPrevious, const QSet<T>& current, const T& inView,
                         bool inViewValid, bool otherAxisInView)
{
    Edge edge;
    if (!hadPrevious || !inViewValid) {
        return edge;
    }
    edge.genuineMove = isGenuineMove(previous, current);
    edge.leftAnId = !previous.isEmpty() && !current.isEmpty() && !(previous - current).isEmpty();
    edge.becameEverywhere = !previous.isEmpty() && current.isEmpty();
    edge.leftEverywhere = previous.isEmpty() && !current.isEmpty();
    edge.onlyInView = current.size() == 1 && current.contains(inView);
    const bool before = otherAxisInView && covers(previous, inView);
    const bool after = otherAxisInView && covers(current, inView);
    if (before) {
        edge.kind = after ? Kind::StayedInView : Kind::Departed;
    } else {
        edge.kind = after ? Kind::Arrived : Kind::StayedHidden;
    }
    return edge;
}

} // namespace detail

/// Classify a desktop-set edit. An empty set means the window is on all desktops.
inline Edge classifyDesktops(const QSet<int>& previous, bool hadPrevious, const QSet<int>& current, int inViewDesktop,
                             bool activityInView)
{
    return detail::classifyAxis(previous, hadPrevious, current, inViewDesktop, inViewDesktop >= 1, activityInView);
}

/// Classify an activity-set edit. An empty set means the window is on all activities.
inline Edge classifyActivities(const QSet<QString>& previous, bool hadPrevious, const QSet<QString>& current,
                               const QString& inViewActivity, bool desktopInView)
{
    return detail::classifyAxis(previous, hadPrevious, current, inViewActivity, !inViewActivity.isEmpty(),
                                desktopInView);
}

} // namespace PhosphorEngineRuntime::WindowContextEdge
