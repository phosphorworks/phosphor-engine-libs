// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/OverflowTarget.h>

#include <QSet>
#include <algorithm>
#include <utility>

namespace PhosphorEngine {

bool screenGeometryLess(const ScreenGeometryEntry& a, const ScreenGeometryEntry& b)
{
    if (a.geometry.x() != b.geometry.x()) {
        return a.geometry.x() < b.geometry.x();
    }
    if (a.geometry.y() != b.geometry.y()) {
        return a.geometry.y() < b.geometry.y();
    }
    if (a.name != b.name) {
        return a.name < b.name;
    }
    return a.screenId < b.screenId;
}

QStringList orderScreensGeometrically(QVector<ScreenGeometryEntry> entries)
{
    std::sort(entries.begin(), entries.end(), screenGeometryLess);
    QStringList ordered;
    ordered.reserve(entries.size());
    for (const ScreenGeometryEntry& entry : std::as_const(entries)) {
        if (!entry.screenId.isEmpty() && !ordered.contains(entry.screenId)) {
            ordered.append(entry.screenId);
        }
    }
    return ordered;
}

QStringList wrappedScreensAfter(const QStringList& orderedScreens, const QString& sourceScreenId)
{
    QStringList result;
    if (orderedScreens.isEmpty()) {
        return result;
    }

    const qsizetype sourceIndex = orderedScreens.indexOf(sourceScreenId);
    const qsizetype count = orderedScreens.size();
    result.reserve(count);

    const auto appendIfNew = [&](const QString& id) {
        if (!id.isEmpty() && id != sourceScreenId && !result.contains(id)) {
            result.append(id);
        }
    };

    if (sourceIndex < 0) {
        for (const QString& id : orderedScreens) {
            appendIfNew(id);
        }
        return result;
    }

    for (qsizetype offset = 1; offset < count; ++offset) {
        appendIfNew(orderedScreens.at((sourceIndex + offset) % count));
    }
    return result;
}

QList<int> wrappedDesktopsAfter(const QList<int>& orderedDesktops, int sourceDesktop)
{
    QList<int> result;
    if (orderedDesktops.isEmpty()) {
        return result;
    }

    const qsizetype sourceIndex = orderedDesktops.indexOf(sourceDesktop);
    const qsizetype count = orderedDesktops.size();
    result.reserve(count);

    const auto appendIfNew = [&](int desktop) {
        if (desktop >= 1 && desktop != sourceDesktop && !result.contains(desktop)) {
            result.append(desktop);
        }
    };

    if (sourceIndex < 0) {
        for (int desktop : orderedDesktops) {
            appendIfNew(desktop);
        }
        return result;
    }

    for (qsizetype offset = 1; offset < count; ++offset) {
        appendIfNew(orderedDesktops.at((sourceIndex + offset) % count));
    }
    return result;
}

OverflowDecision resolveOverflowTarget(const OverflowQuery& query)
{
    if (query.behavior == OverflowMoveMode::None) {
        return {};
    }
    if (query.sticky || query.multiDesktop || query.transient || query.fullscreen || query.ruleRouted || query.restored
        || query.alreadyMoved) {
        return {};
    }

    QSet<std::pair<QString, int>> visited;

    const auto tryList = [&](const QVector<OverflowCandidate>& candidates, bool isDesktopMove) -> OverflowDecision {
        for (const OverflowCandidate& c : candidates) {
            if (c.screenId.isEmpty() || c.desktop < 1) {
                continue;
            }
            if (c.screenId == query.sourceScreenId && c.desktop == query.sourceDesktop) {
                continue;
            }
            const std::pair<QString, int> key{c.screenId, c.desktop};
            if (visited.contains(key)) {
                continue;
            }
            visited.insert(key);

            if (c.activity != query.sourceActivity) {
                continue;
            }
            if (c.mode != query.sourceMode) {
                continue;
            }
            if (c.excluded || !c.hasRoom) {
                continue;
            }
            return OverflowDecision{
                .shouldMove = true,
                .targetScreenId = c.screenId,
                .targetDesktop = c.desktop,
                .isDesktopMove = isDesktopMove,
            };
        }
        return {};
    };

    switch (query.behavior) {
    case OverflowMoveMode::NextScreen:
        return tryList(query.screenCandidates, false);
    case OverflowMoveMode::NextDesktop:
        return tryList(query.desktopCandidates, true);
    case OverflowMoveMode::NextScreenThenDesktop: {
        OverflowDecision screenPick = tryList(query.screenCandidates, false);
        if (screenPick.shouldMove) {
            return screenPick;
        }
        return tryList(query.desktopCandidates, true);
    }
    case OverflowMoveMode::None:
        break;
    }
    return {};
}

} // namespace PhosphorEngine
