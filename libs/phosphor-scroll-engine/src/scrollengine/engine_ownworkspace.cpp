// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The way back from an own workspace. The workspace controller marks the
// window's hold as returning (returnFromOwnWorkspace) before it moves the
// window back. The switch to the origin then gives the window its slot and
// the strip's focus before the switch's batch (placeReturningWindows).
// Before the controller issues the switch, prepareReveal lays out the hidden
// origin with the window in that slot. The compositor then shows the desktop
// already laid out. engine_float.cpp takes the hold. engine_lifecycle.cpp has
// the arrival arm, which a return without the switch still takes.

#include <PhosphorScrollEngine/ScrollEngine.h>

#include <PhosphorScreens/Manager.h>

#include "scrollenginelogging.h"
#include "scrollpark_p.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSize>

namespace PhosphorScrollEngine {

bool ScrollEngine::insertAtOwnWorkspaceSlot(ScrollStrip& strip, const QString& windowId, const OwnWorkspaceHold& hold,
                                            const ScrollLayoutParams& params, int minWidth, int minHeight) const
{
    const int stackColumn = hold.stackAnchor.isEmpty() ? -1 : strip.columnOfWindow(hold.stackAnchor);
    if (stackColumn >= 0
        && strip.insertWindowIntoColumnAt(stackColumn, hold.tileIndex, windowId, params, minWidth, minHeight)) {
        return true;
    }
    const int leftColumn = hold.leftAnchor.isEmpty() ? -1 : strip.columnOfWindow(hold.leftAnchor);
    if (!hold.leftAnchor.isEmpty() && leftColumn < 0) {
        return false;
    }
    const int insertAt = hold.leftAnchor.isEmpty() ? 0 : leftColumn + 1;
    const int linkLeftCol = hold.linkLeftAnchor.isEmpty() ? -1 : strip.columnOfWindow(hold.linkLeftAnchor);
    const int linkRightCol = hold.linkRightAnchor.isEmpty() ? -1 : strip.columnOfWindow(hold.linkRightAnchor);
    int seedLinkId = 0;
    const bool anchorAdjacent =
        (linkLeftCol >= 0 && linkLeftCol == insertAt - 1) || (linkRightCol >= 0 && linkRightCol == insertAt);
    if (anchorAdjacent && insertAt > 0 && insertAt < strip.columnCount()) {
        const int leftLink = strip.columns().at(insertAt - 1).linkId;
        const int rightLink = strip.columns().at(insertAt).linkId;
        if (leftLink > 0 && leftLink == rightLink) {
            seedLinkId = leftLink;
        }
    }
    if (!strip.insertWindowAt(insertAt, windowId, hold.width, hold.display, params, seedLinkId)) {
        return false;
    }
    // insertWindowAt leaves the minimum to its caller.
    strip.setWindowMinimumSize(windowId, minWidth, minHeight);
    const int placedCol = strip.columnOfWindow(windowId);
    if (placedCol >= 0) {
        if (!hold.linkLeftAnchor.isEmpty() && placedCol > 0
            && strip.columnOfWindow(hold.linkLeftAnchor) == placedCol - 1) {
            strip.linkColumns(placedCol - 1, placedCol);
        }
        if (!hold.linkRightAnchor.isEmpty() && placedCol + 1 < strip.columnCount()
            && strip.columnOfWindow(hold.linkRightAnchor) == placedCol + 1) {
            strip.linkColumns(placedCol, placedCol + 1);
        }
    }
    return true;
}

void ScrollEngine::returnFromOwnWorkspace(const QString& rawWindowId)
{
    const QString id = canonicalizeForLookup(rawWindowId);
    const auto it = m_ownWorkspaceHolds.find(id);
    // Only a hold of a trip from a strip of this engine has a slot to return
    // to. An arrival-only hold (maximizeToEdgesOnArrival) has no origin.
    if (it == m_ownWorkspaceHolds.end() || it->origin.screenId.isEmpty()) {
        return;
    }
    it->returning = true;
    // The window's tile on the own workspace knows its minimum. The compositor
    // reports it at open and on a change only, and the switch places the
    // window before the compositor announces it again.
    for (const PhosphorEngine::PlacementStateKey& key : m_states.membershipsForWindow(id)) {
        const ScrollState* state = m_states.stateForKey(key);
        if (!state) {
            continue;
        }
        for (const Column& column : state->strip().columns()) {
            for (const Tile& tile : column.tiles) {
                if (tile.windowId == id) {
                    // The window has one tile in the strip of its own
                    // workspace, so the first one found is the one.
                    it->minWidth = tile.minWidth;
                    it->minHeight = tile.minHeight;
                    return;
                }
            }
        }
    }
}

void ScrollEngine::placeReturningWindows(const QString& screenId)
{
    if (m_ownWorkspaceHolds.isEmpty() || !m_scrollingScreens.contains(screenId)) {
        return;
    }
    const PhosphorEngine::PlacementStateKey key = currentKeyForScreen(screenId);
    QStringList returning;
    for (auto it = m_ownWorkspaceHolds.constBegin(); it != m_ownWorkspaceHolds.constEnd(); ++it) {
        if (it->returning && !it->arrivedElsewhere && it->origin == key) {
            returning.append(it.key());
        }
    }
    if (returning.isEmpty()) {
        return;
    }
    // The origin's strip must still be there, and not be under a restore. The
    // arrival arm places a hold whose strip went away (it builds a state for
    // it), and joins a hold to a strip that is still in the stash.
    ScrollState* state = m_states.stateForKey(key);
    if (!state || m_stripStash.contains(key)) {
        return;
    }
    const ScrollLayoutParams params = layoutParamsForKey(key);
    bool placed = false;
    for (const QString& windowId : std::as_const(returning)) {
        if (state->strip().containsWindow(windowId) || state->isFloating(windowId)) {
            m_ownWorkspaceHolds.remove(windowId);
            continue;
        }
        // The compositor reports the window's new desktop before the switch,
        // and that report releases the window from its own workspace. A window
        // that another context still holds did not come here: the move was
        // refused, or the user sent the window elsewhere on the way. It keeps
        // its hold, and its arrival decides. To place it here would take it
        // from where the compositor shows it, and the late release of that
        // context would then close it here.
        if (!m_states.membershipsForWindow(windowId).isEmpty()) {
            continue;
        }
        const OwnWorkspaceHold hold = m_ownWorkspaceHolds.value(windowId);
        // Membership before the insert, as windowOpened does. The memories of
        // the own workspace's strip describe rects there.
        m_states.addMembership(windowId, key);
        m_lastAppliedRect.remove(windowId);
        m_parkedScrollEdge.remove(windowId);
        m_lastAppliedWindowedFs.remove(windowId);
        m_lastAppliedMaximizedToEdges.remove(windowId);
        if (!insertAtOwnWorkspaceSlot(state->strip(), windowId, hold, params, hold.minWidth, hold.minHeight)) {
            // Neither anchor survived. The arrival places the window next to
            // the focus, as an ordinary return does.
            m_states.removeMembership(windowId, key);
            continue;
        }
        // The controller activates the window with the move, so the strip
        // takes the focus with it.
        state->strip().focusWindow(windowId, params);
        m_ownWorkspaceHolds.remove(windowId);
        consumePendingInitialOrder(screenId, windowId);
        placed = true;
        qCInfo(lcScrollEngine) << "own workspace return:" << windowId << "back in its slot on desktop" << key.desktop
                               << "of" << screenId << "with the switch";
    }
    if (placed) {
        m_activeScreen = screenId;
        // The switch's batch carries the strip: forced, because the rects of
        // the windows placed here were never applied on this strip.
        m_forceEmitScreens.insert(screenId);
        scheduleRetileForScreen(screenId);
        Q_EMIT placementChanged(screenId);
    }
}

ScrollEngine::ParkFrame ScrollEngine::parkFrameFor(const QString& screenId, const ScrollLayoutParams& params) const
{
    // screens() copies the vector. This runs once per layout, and on every
    // tick of an edge auto-scroll. The copy is a handful of small structs, and
    // a cache would need its own invalidation on a screen change.
    ParkFrame frame;
    frame.screenRect = m_screenManager ? m_screenManager->screenGeometry(screenId)
                                       : (m_screenGeometryProvider ? m_screenGeometryProvider(screenId) : QRect());
    if (!frame.screenRect.isValid()) {
        frame.screenRect = params.workArea;
    }
    int unionBottom = frame.screenRect.bottom();
    if (m_screenManager) {
        const auto allScreens = m_screenManager->screens();
        frame.otherScreens.emplace();
        for (const auto& s : allScreens) {
            unionBottom = qMax(unionBottom, s.geometry.bottom());
            if (s.geometry != frame.screenRect) {
                frame.otherScreens->append(s.geometry);
            }
        }
    } else if (m_allScreenGeometriesProvider) {
        const QList<QRect> allRects = m_allScreenGeometriesProvider();
        frame.otherScreens.emplace();
        for (const QRect& r : allRects) {
            unionBottom = qMax(unionBottom, r.bottom());
            if (r != frame.screenRect) {
                frame.otherScreens->append(r);
            }
        }
    }
    frame.parkTop = unionBottom + 1 + Detail::kParkMargin;
    return frame;
}

QHash<QString, QSize> ScrollEngine::tileMinSizesFor(const ScrollStrip& strip, const ScrollLayoutParams& params) const
{
    QHash<QString, QSize> sizes;
    if (!params.respectMinimumSize) {
        return sizes;
    }
    const bool horizontal = params.axis.isHorizontal();
    for (const Column& column : strip.columns()) {
        for (const Tile& tile : column.tiles) {
            const int committedMain = committedPeekPx(tile.windowId, params.axis);
            sizes.insert(tile.windowId,
                         horizontal ? QSize(qMax(tile.minWidth, committedMain), tile.minHeight)
                                    : QSize(tile.minWidth, qMax(tile.minHeight, committedMain)));
        }
    }
    return sizes;
}

void ScrollEngine::prepareReveal(const QString& screenId, int desktop)
{
    if (screenId.isEmpty() || desktop < 1 || m_context.stickyPinnedDesktop(screenId) > 0) {
        // A pinned screen shows the pinned strip on every desktop, so the
        // switch reveals nothing new.
        return;
    }
    const PhosphorEngine::PlacementStateKey current = currentKeyForScreen(screenId);
    PhosphorEngine::PlacementStateKey key = current;
    key.desktop = desktop;
    if (key == current) {
        return;
    }
    const ScrollState* state = m_states.stateForKey(key);
    if (!state) {
        return;
    }
    const ScrollLayoutParams params = layoutParamsForKey(key);
    if (!params.workArea.isValid()) {
        return;
    }
    // A copy: the strip changes when the switch places the returning windows
    // (placeReturningWindows), on the same rules, so the batch after the
    // switch resolves these rects again.
    ScrollStrip strip = state->strip();
    QSet<QString> returning;
    if (!m_stripStash.contains(key)) {
        for (auto it = m_ownWorkspaceHolds.constBegin(); it != m_ownWorkspaceHolds.constEnd(); ++it) {
            if (!it->returning || it->arrivedElsewhere || it->origin != key || strip.containsWindow(it.key())) {
                continue;
            }
            if (insertAtOwnWorkspaceSlot(strip, it.key(), *it, params, it->minWidth, it->minHeight)) {
                strip.focusWindow(it.key(), params);
                returning.insert(it.key());
            }
        }
    }
    // applyLayout's own steps before it resolves: a strip laid out under
    // another axis centers its active column, then the centering policy runs.
    if (state->hasResolvedAxis() && state->resolvedAxis() != params.axis) {
        strip.centerActiveColumn(params);
    }
    strip.updateViewForFocus(params);
    const ResolvedStrip resolved = strip.relayout(params);
    if (resolved.columns.isEmpty()) {
        return;
    }
    const ParkFrame frame = parkFrameFor(screenId, params);
    QHash<QString, QSize> minSizes = tileMinSizesFor(strip, params);
    // A returning window still has the memories of its own workspace here:
    // its committed extents and its park edge. The release that moves it
    // forgets them before the switch, so the switch's batch resolves it from
    // its tile alone, as this layout must too.
    if (params.respectMinimumSize) {
        for (const QString& windowId : std::as_const(returning)) {
            const OwnWorkspaceHold hold = m_ownWorkspaceHolds.value(windowId);
            minSizes.insert(windowId, QSize(hold.minWidth, hold.minHeight));
        }
    }
    // The park edges of the hidden context. A window that also has a tile in
    // view keeps the edge of that tile in the live memo, and the edge of its
    // tile here in the stash of this context.
    const QHash<QString, QString> stashedEdges = m_contextParkedEdge.value(key);
    QJsonArray entries;
    for (const ResolvedColumn& column : resolved.columns) {
        for (const ResolvedTile& tile : column.tiles) {
            if (!m_interactiveDragWindow.isEmpty() && tile.windowId == m_interactiveDragWindow) {
                continue;
            }
            const Detail::ParkInputs parkIn =
                Detail::parkInputsFor(tile, column, params, frame.screenRect, frame.parkTop, frame.otherScreens,
                                      params.respectMinimumSize ? minSizes.value(tile.windowId, QSize(0, 0)) : QSize());
            const QString edge = returning.contains(tile.windowId) ? QString()
                : stashedEdges.contains(tile.windowId)             ? stashedEdges.value(tile.windowId)
                                                                   : m_parkedScrollEdge.value(tile.windowId);
            const QRect rect = Detail::resolveTilePlacement(parkIn, edge).rect;
            QJsonObject entry;
            entry[QLatin1String("windowId")] = tile.windowId;
            entry[QLatin1String("screenId")] = screenId;
            entry[QLatin1String("x")] = rect.x();
            entry[QLatin1String("y")] = rect.y();
            entry[QLatin1String("width")] = rect.width();
            entry[QLatin1String("height")] = rect.height();
            entries.append(entry);
        }
    }
    if (entries.isEmpty()) {
        return;
    }
    qCInfo(lcScrollEngine) << "prepareReveal: laid out desktop" << desktop << "of" << screenId << "before it shows,"
                           << entries.size() << "window(s)";
    Q_EMIT hiddenWindowsTiled(QString::fromUtf8(QJsonDocument(entries).toJson(QJsonDocument::Compact)));
}

} // namespace PhosphorScrollEngine
