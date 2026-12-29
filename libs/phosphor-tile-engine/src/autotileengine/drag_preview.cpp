// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Own header
#include <PhosphorTileEngine/AutotileEngine.h>

// Project headers
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/ITileAlgorithmRegistry.h>
#include <PhosphorGeometry/GeometryUtils.h>
#include <PhosphorTileEngine/AutotileConfig.h>
#include <PhosphorTileEngine/NavigationController.h>
#include <PhosphorTileEngine/PerScreenConfigResolver.h>
#include <PhosphorTiles/AlgorithmPreviewParams.h>
#include <PhosphorTiles/TilingAlgorithm.h>
// DwindleMemoryAlgorithm.h no longer needed — prepareTilingState() is virtual on PhosphorTiles::TilingAlgorithm
#include <PhosphorTiles/TilingState.h>
#include <PhosphorTiles/TilingStateStore.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorEngine/PerScreenKeys.h>
#include <PhosphorTiles/AutotileConstants.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include "tileenginelogging.h"
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include "engine_internal.h"

// Qt and std
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QScopeGuard>
#include <QScreen>
#include <QTimer>
#include <QVarLengthArray>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace PhosphorTileEngine {

bool AutotileEngine::beginDragInsertPreview(const QString& rawWindowId, const QString& screenId)
{
    // Neither D-Bus caller canonicalizes, and every m_states lookup below keys on
    // the canonical id. canonicalizeForLookup, NOT canonicalizeWindowId: a drag
    // preview is a transient view of an existing window, not a registration
    // point, so it must not mint a canonical entry in m_canonicalByInstance for
    // an id the engine has never tracked — an unknown window falls through as its
    // raw self and the hadPriorState lookup below simply misses, exactly as it
    // does today.
    const QString windowId = canonicalizeForLookup(rawWindowId);
    if (windowId.isEmpty() || screenId.isEmpty() || !isAutotileScreen(screenId)) {
        return false;
    }
    if (m_dragInsertPreview) {
        // A preview is already active — cancel it first so we don't leak state.
        cancelDragInsertPreview();
    }
    PhosphorTiles::TilingState* targetState = tilingStateForScreen(screenId);
    if (!targetState) {
        return false;
    }

    DragInsertPreview preview;
    preview.windowId = windowId;
    preview.targetScreenId = screenId;

    const TilingStateKey targetKey = currentKeyForScreen(screenId);
    preview.targetKey = targetKey;

    // Capture prior engine state (if any) for restoration on cancel.
    // Look up the prior PhosphorTiles::TilingState once and reuse below to avoid a redundant
    // m_states hash lookup in the cross-screen branch.
    PhosphorTiles::TilingState* priorState = nullptr;
    // The membership the drag STARTED from, which for a multi-desktop window
    // is the one on the desktop in view — the primary. A window with a place
    // on another of its desktops only gets a new one here.
    if (const auto priorKey = m_states.windowKey(windowId);
        priorKey && !hasPlaceOnlyOnAnotherDesktop(windowId, targetKey)) {
        preview.hadPriorState = true;
        preview.priorKey = *priorKey;
        // Whole-KEY equality (screen AND desktop AND activity), so the name
        // undersells it: a same-screen drag across a desktop switch reads
        // false. That is what the restore paths want — they key off the
        // context, not the output — but do not read the field as "the two
        // screen ids match".
        preview.priorSameScreen = (preview.priorKey == targetKey);
        priorState = m_states.stateForKey(preview.priorKey);
        if (priorState) {
            preview.priorRawIndex = priorState->windowIndex(windowId);
            preview.priorFloating = priorState->isFloating(windowId);
            preview.priorEngineFloat = priorState->isEngineFloat(windowId);
        }
        // Capture the overflow mark BEFORE the drag moves the window. Cancel
        // re-floats it, and without the mark it would come back floating but
        // UNMARKED, which capturePlacement then records as a phantom USER
        // float and recoverIfRoom never auto-recovers, because that walks
        // m_overflow only.
        preview.priorOverflow = preview.priorFloating && m_overflow.isOverflowIn(windowId, preview.priorKey);
    }

    if (preview.hadPriorState && preview.priorSameScreen) {
        // Same-screen reorder: unfloat if it was floating, otherwise leave in place.
        // The first updateDragInsertPreview() call will reposition within the stack.
        if (preview.priorFloating) {
            targetState->setFloating(windowId, false);
            m_overflow.clearOverflowIn(windowId, preview.priorKey);
        }
    } else {
        // Cross-screen adoption or fresh adoption: remove from prior state (if any)
        // and append to the target state's tiled list.
        if (preview.hadPriorState && priorState) {
            priorState->removeWindow(windowId);
            // The window leaves that context, and its mark there goes with
            // it. A cancel puts both back.
            if (preview.priorOverflow) {
                m_overflow.clearOverflowIn(windowId, preview.priorKey);
            }
        }
        if (targetState->containsWindow(windowId)) {
            // Defensive: a stale forward TilingState left the window in the target
            // state without a matching m_states reverse-map (windowKeys) entry.
            // Remove it first so addWindow() can place it cleanly at the end.
            targetState->removeWindow(windowId);
        }
        targetState->addWindow(windowId);
        // Only the membership the drag started from moves; a window present on
        // the prior screen's other desktops keeps those places through the
        // hold (the commit takes them, the cancel leaves them).
        if (preview.hadPriorState) {
            m_states.migrate(windowId, preview.priorKey, targetKey);
        } else {
            m_states.addMembership(windowId, targetKey);
        }
    }

    // Evict last tiled neighbor if adoption pushed us over the cap for the
    // target screen. Skipped when the dragged window was already tiled on
    // target (same-screen reorder with priorFloating=false) because that
    // doesn't grow the count.
    //
    // ONE victim, deliberately. An adoption grows the count by exactly one,
    // so one eviction restores the cap. A state ALREADY over cap — MaxWindows
    // lowered while windows were tiled — stays over by whatever it was, and
    // the drag does not become the moment that mass-floats the excess. That
    // belongs to the retile the setting change itself triggers, not to a
    // user's drag, and the preview only knows how to undo the one eviction it
    // made.
    //
    // Uses effectiveMaxWindows(screenId) so per-screen MaxWindows overrides
    // and global Unlimited mode are both honored consistently — the per-
    // screen override wins even when global is Unlimited, matching the
    // PerScreenConfigResolver priority chain.
    //
    // setFloating preserves the victim's raw position in m_windowOrder, so
    // cancel can restore it with a simple unfloat — no index bookkeeping
    // needed.
    const int maxWindows = effectiveMaxWindows(screenId);
    if (maxWindows > 0 && targetState->tiledWindowCount() > maxWindows) {
        const PhosphorTiles::TilingStateStore& targetStore = targetState->store();
        const auto order = targetStore.orderSlots();
        QString victim;
        for (size_t i = order.size(); i > 0; --i) {
            const uint32_t s = order[i - 1];
            if (targetStore.isSlotFloating(s)) {
                continue;
            }
            const QString& candidate = targetStore.slotWindowId(s);
            if (candidate != windowId) {
                victim = candidate;
                break;
            }
        }
        if (!victim.isEmpty()) {
            preview.evictedWindowId = victim;
            targetState->setFloating(victim, true);
            // An eviction float is an OVERFLOW float, not a user float,
            // and the distinction is load-bearing in two places:
            // capturePlacement records an unmarked float as stateFloating
            // (so it comes back floating after a restart, where an
            // overflow float must record as stateTiled and re-tile), and
            // recoverIfRoom only walks m_overflow, so an unmarked victim
            // is never auto-recovered when a slot frees. The usual
            // backstop does not cover it either: applyOverflow is fed
            // tiledWindows(), which this window has just left.
            m_overflow.markOverflow(victim, targetKey);
        }
    }

    preview.lastInsertIndex = targetState->tiledWindowIndex(windowId);

    if (preview.lastInsertIndex < 0) {
        // Something went wrong: window isn't in the tiled list after the setup above.
        // Roll back the prior-state capture so we don't leave the engine in a bad state.
        if (!preview.evictedWindowId.isEmpty()) {
            targetState->setFloating(preview.evictedWindowId, false);
            // Paired with the markOverflow in the eviction block above, like
            // the cancel path's restore: the victim is tiled again, so a
            // standing mark would misclassify it everywhere the overflow
            // KIND matters (capturePlacement, recoverIfRoom).
            m_overflow.clearOverflowIn(preview.evictedWindowId, targetKey);
        }
        if (preview.hadPriorState && preview.priorSameScreen) {
            // Same-screen: we only mutated the floating flag (if priorFloating).
            // Re-float to restore the original state.
            if (preview.priorFloating) {
                targetState->setFloating(windowId, true);
                if (preview.priorEngineFloat) {
                    targetState->markEngineFloat(windowId);
                }
                // Restore the KIND of float too (the cancel path's idiom):
                // the capture above cleared the overflow mark, and a
                // floating-but-unmarked window reads as a user float that
                // recoverIfRoom never auto-recovers.
                if (preview.priorOverflow) {
                    m_overflow.markOverflow(windowId, targetKey);
                }
            }
        } else if (preview.hadPriorState) {
            // Cross-screen: we removed from prior state and added to target.
            // Undo both.
            targetState->removeWindow(windowId);
            if (PhosphorTiles::TilingState* priorState = m_states.stateForKey(preview.priorKey)) {
                priorState->addWindow(windowId, preview.priorRawIndex);
                if (preview.priorFloating) {
                    priorState->setFloating(windowId, true);
                    if (preview.priorEngineFloat) {
                        priorState->markEngineFloat(windowId);
                    }
                    if (preview.priorOverflow) {
                        m_overflow.markOverflow(windowId, preview.priorKey);
                    }
                }
                m_states.migrate(windowId, targetKey, preview.priorKey);
            } else {
                m_states.removeMembership(windowId, targetKey);
            }
        } else {
            // Fresh adoption: just undo the add.
            targetState->removeWindow(windowId);
            m_states.removeMembership(windowId, targetKey);
        }
        return false;
    }

    m_dragInsertPreview = preview;
    // Retile target (filtered) so the dragged window is skipped in the batch
    // while neighbors animate into the new layout.
    retileAfterOperation(screenId, /*operationSucceeded=*/true);
    // If we removed the window from a different screen, retile that one too so
    // its remaining windows fill the gap left by the departure.
    if (preview.hadPriorState && !preview.priorSameScreen) {
        retileContextAfterChange(preview.priorKey);
    }
    return true;
}

void AutotileEngine::updateDragInsertPreview(int insertIndex)
{
    if (!m_dragInsertPreview) {
        return;
    }
    PhosphorTiles::TilingState* state = tilingStateForScreen(m_dragInsertPreview->targetScreenId);
    if (!state) {
        return;
    }
    const int tileCount = state->tiledWindowCount();
    if (tileCount <= 0) {
        return;
    }
    const int clamped = std::clamp(insertIndex, 0, tileCount - 1);
    if (clamped == m_dragInsertPreview->lastInsertIndex) {
        return; // No change — avoid redundant retile.
    }
    if (!state->moveToTiledPosition(m_dragInsertPreview->windowId, clamped)) {
        return;
    }
    m_dragInsertPreview->lastInsertIndex = clamped;
    retileAfterOperation(m_dragInsertPreview->targetScreenId, /*operationSucceeded=*/true);
}

void AutotileEngine::updateDragInsertPreview(const DragInsertTarget& target)
{
    // Interface seam: an invalid target is ignored, never clamped (the
    // engine-local int form clamps; that contract stays on its side).
    if (target.isValid()) {
        updateDragInsertPreview(target.primary);
    }
}

AutotileEngine::DragInsertTarget AutotileEngine::computeDragInsertTargetAtPoint(const QString& screenId,
                                                                                const QPoint& cursorPos) const
{
    DragInsertTarget target;
    target.primary = computeDragInsertIndexAtPoint(screenId, cursorPos);
    return target;
}

AutotileEngine::DragInsertTarget AutotileEngine::computeDragInsertTargetForProxyCell(const QString& screenId,
                                                                                     const QString& cellId,
                                                                                     const QString& /*draggedWindowId*/,
                                                                                     bool /*asTab*/) const
{
    DragInsertTarget target;
    if (screenId.isEmpty() || !isAutotileScreen(screenId)) {
        return target;
    }
    const auto it = m_states.states().constFind(currentKeyForScreen(screenId));
    const PhosphorTiles::TilingState* state = (it != m_states.states().constEnd()) ? it.value() : nullptr;
    const int tiledCount = state ? state->tiledWindowCount() : 0;
    if (tiledCount == 0) {
        if (cellId.isEmpty()) {
            target.primary = 0;
        }
        return target;
    }
    if (cellId.isEmpty()) {
        return target;
    }
    const QString canonicalCell = canonicalizeForLookup(cellId);
    int idx = state->tiledWindowIndex(canonicalCell);
    if (idx < 0 && canonicalCell != cellId) {
        idx = state->tiledWindowIndex(cellId);
    }
    if (idx < 0 && m_dragInsertPreview
        && PhosphorScreens::ScreenIdentity::screensMatch(m_dragInsertPreview->targetScreenId, screenId)
        && !m_dragInsertPreview->evictedWindowId.isEmpty()
        && (canonicalCell == m_dragInsertPreview->evictedWindowId || cellId == m_dragInsertPreview->evictedWindowId)) {
        idx = tiledCount - 1;
    }
    if (idx >= 0) {
        target.primary = idx;
    }
    return target;
}

void AutotileEngine::commitDragInsertPreview()
{
    if (!m_dragInsertPreview) {
        return;
    }
    const QString targetScreenId = m_dragInsertPreview->targetScreenId;
    const QString windowId = m_dragInsertPreview->windowId;
    const QString evictedWindowId = m_dragInsertPreview->evictedWindowId;
    const bool crossScreenAdoption = m_dragInsertPreview->hadPriorState && !m_dragInsertPreview->priorSameScreen;
    const bool freshAdoption = !m_dragInsertPreview->hadPriorState;
    // Same-screen reorders that unfloated the window also need the WTS sync
    // below so the daemon drops its stale "floating" bookkeeping.
    const bool sameScreenUnfloat = m_dragInsertPreview->hadPriorState && m_dragInsertPreview->priorSameScreen
        && m_dragInsertPreview->priorFloating;
    const bool hadPriorState = m_dragInsertPreview->hadPriorState;
    const PhosphorEngine::PlacementStateKey priorKey = m_dragInsertPreview->priorKey;
    const PhosphorEngine::PlacementStateKey targetKey = m_dragInsertPreview->targetKey;
    m_dragInsertPreview.reset();
    clearWaitingSplitShares(targetKey);
    if (hadPriorState && priorKey != targetKey) {
        dropWaitingSplitShare(priorKey, windowId);
    }
    if (crossScreenAdoption) {
        // The window left its prior OUTPUT for good: the places it held on
        // that screen's other desktops go with it (begin moved only the one
        // the drag started from, so a cancel could leave them alone).
        dropFromOtherContexts(windowId, targetKey);
    }
    // Retile target without the filter so the dragged window's geometry is
    // applied on the next windowsTiled emission (KWin's interactive move has
    // ended and will accept the geometry set).
    retileAfterOperation(targetScreenId, /*operationSucceeded=*/true);
    // Emit a float-state sync signal whenever the window's tiling/floating
    // state changed as a result of this drag: cross-screen adoption, fresh
    // adoption, or a same-screen unfloat. Passing floating=false routes
    // through the no-restore path (windowFloatingStateSynced), avoiding the
    // geometry-restore teleport of windowFloatingChanged.
    if (crossScreenAdoption || freshAdoption || sameScreenUnfloat) {
        Q_EMIT windowFloatingStateSynced(windowId, false, targetScreenId);
    }
    // Evicted neighbor: route through the batch-float path so the daemon
    // restores its pre-tile geometry in one pass. Without this the victim
    // would stay stuck in its old tile rect visually while flagged floating
    // in PhosphorTiles::TilingState.
    if (!evictedWindowId.isEmpty()) {
        Q_EMIT windowsBatchFloated(QStringList{evictedWindowId}, targetScreenId);
    }
}

void AutotileEngine::cancelDragInsertPreview(bool dragStillActive)
{
    if (!m_dragInsertPreview) {
        return;
    }
    const DragInsertPreview p = *m_dragInsertPreview;
    m_dragInsertPreview.reset();

    // Mid-drag cancel (insert trigger released, or the screen/desktop changed
    // under a live drag): the user is still holding the window, so the retiles
    // below must keep skipping its geometry exactly as the preview filter did.
    // Without this, resetting the preview first meant the cancel's own retile
    // applied the tile rect to the window in the user's hand — a float-mode
    // drag visibly grew to tile size the moment the trigger was released
    // (discussion #1028 follow-up). The drop-time cancel passes false and
    // keeps the snap-back behavior.
    //
    // Identity gate: the adaptor derives dragStillActive from session
    // liveness, so a stale preview swept at the START of a new drag arrives
    // here with dragStillActive=true even though nobody holds ITS window —
    // suppressing the snap-back would park that window at the previewed rect.
    // When the daemon's interactive-drag mark is set and names a different
    // window, trust the mark over the flag. An empty mark (engine driven
    // without a daemon, as in the unit tests) keeps the flag's word.
    if (dragStillActive && !m_interactiveDragWindow.isEmpty() && m_interactiveDragWindow != p.windowId) {
        dragStillActive = false;
    }
    if (dragStillActive) {
        m_dragCancelFilterWindowId = p.windowId;
    }
    const auto clearCancelFilter = qScopeGuard([this] {
        m_dragCancelFilterWindowId.clear();
    });

    PhosphorTiles::TilingState* targetState = tilingStateForScreen(p.targetScreenId);

    // Restore eviction first: setFloating(false) returns the victim to its
    // original raw-order slot, making the subsequent restoration logic see
    // the same tiled list the user started with.
    if (!p.evictedWindowId.isEmpty() && targetState) {
        targetState->setFloating(p.evictedWindowId, false);
        // Paired with the markOverflow in begin's eviction block: the victim is
        // tiled again, so it is no longer overflowing.
        m_overflow.clearOverflowIn(p.evictedWindowId, p.targetKey);
    }

    if (p.hadPriorState && p.priorSameScreen) {
        // Same-screen path: window was already in targetState at begin time.
        // Move it back to its original raw index and restore floating flag.
        if (targetState) {
            targetState->moveToPosition(p.windowId, p.priorRawIndex);
            if (p.priorFloating) {
                targetState->setFloating(p.windowId, true);
                if (p.priorEngineFloat) {
                    targetState->markEngineFloat(p.windowId);
                }
                // Restore the KIND of float, not just the flag. begin cleared
                // the overflow mark when it unfloated; re-floating without it
                // would leave the window floating-but-unmarked, which reads as
                // a user float everywhere it matters.
                if (p.priorOverflow) {
                    m_overflow.markOverflow(p.windowId, p.targetKey);
                }
            }
        }
    } else {
        // Cross-screen / fresh adoption path. If the window came from another
        // state that still exists, restore it there. If the prior state was
        // evicted (desktop/VS reconfigure between begin and cancel) we cannot
        // restore — in that case leave the window in target rather than
        // orphaning it, and notify WTS so bookkeeping stays consistent.
        PhosphorTiles::TilingState* priorState = (p.hadPriorState) ? m_states.stateForKey(p.priorKey) : nullptr;
        if (p.hadPriorState && !priorState) {
            // m_states already points at target from begin(); leave
            // it there and let the window live in target state.
            Q_EMIT windowFloatingStateSynced(p.windowId, false, p.targetScreenId);
        } else {
            if (targetState) {
                targetState->removeWindow(p.windowId);
            }
            if (priorState) {
                // Defensive: if the prior state was torn down and rebuilt
                // between begin() and cancel(), it may already contain an
                // entry for this window (e.g. the rebuild re-adopted it from
                // a pending order). Mirror the begin() guard so addWindow()
                // can place it at the captured raw index cleanly.
                if (priorState->containsWindow(p.windowId)) {
                    priorState->removeWindow(p.windowId);
                }
                priorState->addWindow(p.windowId, p.priorRawIndex);
                if (p.priorFloating) {
                    priorState->setFloating(p.windowId, true);
                    if (p.priorEngineFloat) {
                        priorState->markEngineFloat(p.windowId);
                    }
                    // The kind of float too, as on the same-screen path.
                    if (p.priorOverflow) {
                        m_overflow.markOverflow(p.windowId, p.priorKey);
                    }
                }
                // The reverse of begin's move; the window's other desktops'
                // places were never touched.
                m_states.migrate(p.windowId, p.targetKey, p.priorKey);
            } else {
                m_states.removeMembership(p.windowId, p.targetKey);
            }
        }
    }

    retileAfterOperation(p.targetScreenId, /*operationSucceeded=*/true);
    if (p.hadPriorState && !p.priorSameScreen) {
        retileContextAfterChange(p.priorKey);
    }
}

void AutotileEngine::setInteractiveDragWindow(const QString& windowId)
{
    // Deliberately NO retile on clear, mirroring the scroll engine: every
    // drop path finalizes on its own (commit retiles unfiltered, ApplyFloat
    // floats the window out and that write retiles, a canceled move has
    // KWin restore the frame), and a defensive retile here would race the
    // async float call.
    // m_heldTiles stays: a canceled drag has no layout, and the last batch still leaves the window out.
    m_interactiveDragWindow = canonicalizeForLookup(windowId);
}

std::optional<AutotileEngine::HeldTile> AutotileEngine::heldTile(const QString& screenId) const
{
    const auto it = m_heldTiles.constFind(screenId);
    // A desktop without tiles gets no layout that ends the place.
    const bool isHere = it != m_heldTiles.constEnd() && it->first == currentKeyForScreen(screenId)
        && isWindowTiled(it->second.windowId) && heldScreenForWindow(it->second.windowId) == screenId;
    return isHere ? std::optional(it->second) : std::nullopt;
}

int AutotileEngine::computeDragInsertIndexAtPoint(const QString& screenId, const QPoint& cursorPos) const
{
    // Preview reads below are gated on the preview OWNING @p screenId. Without
    // the gate, a query for a stateless sibling screen inherited this drag's
    // remembered index and its past-the-cap hold — the scrolling twin carries
    // the same guard for the same reason.
    const bool previewOwnsScreen = m_dragInsertPreview
        && PhosphorIdentity::VirtualScreenId::samePhysical(m_dragInsertPreview->targetScreenId, screenId);
    // Const-correct lookup: avoid tilingStateForScreen() which may create state.
    auto it = m_states.states().constFind(currentKeyForScreen(screenId));
    if (it == m_states.states().constEnd() || !it.value()) {
        return -1;
    }
    const PhosphorTiles::TilingState* state = it.value();
    const PhosphorTiles::TilingStateStore& store = state->store();
    const QVector<QRect>& zones = store.calculatedZones();
    if (zones.isEmpty()) {
        return 0;
    }
    const int tiledCount = store.tiledWindowCount();
    // Walk zones in order; return the first zone whose rect contains the cursor.
    // Do NOT skip the dragged window's own zone — cursor-over-own-zone must be a
    // stable identity (return its current index), otherwise we force a shuffle
    // to some neighbor slot which immediately re-matches under the cursor and
    // oscillates every dragMoved tick.
    //
    // maxWindows may cap the layout so zones.size() < tiledCount. In that
    // case, windows past `limit` have no zone and can't be hit-tested. If the
    // dragged window fell past the cap (e.g. evicted-to-floating in a tight
    // monocle-style layout), the stable-identity contract can't hold — hold
    // the preview at its last index instead.
    const int limit = std::min(static_cast<int>(zones.size()), tiledCount);
    const int draggedIdx = previewOwnsScreen ? store.tiledWindowIndex(m_dragInsertPreview->windowId) : -1;
    const bool draggedBeyondCap = draggedIdx >= 0 && draggedIdx >= limit;
    if (!draggedBeyondCap) {
        for (int i = 0; i < limit; ++i) {
            if (zones[i].contains(cursorPos)) {
                return i;
            }
        }
    }
    // Cursor isn't over any zone (or the dragged window is past the cap) —
    // hold the preview at its current index to avoid snapping to an endpoint.
    if (previewOwnsScreen && m_dragInsertPreview->lastInsertIndex >= 0) {
        return m_dragInsertPreview->lastInsertIndex;
    }
    return tiledCount == 0 ? 0 : tiledCount - 1;
}

} // namespace PhosphorTileEngine
