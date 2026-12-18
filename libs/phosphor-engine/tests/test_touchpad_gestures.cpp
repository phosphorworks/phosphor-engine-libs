// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/TouchpadGestures.h>

#include <QTest>

using namespace PhosphorEngine::TouchpadGestures;

class TestTouchpadGestures : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void defaultConfigLeavesTwoFingerFreeAndReportsConflicts()
    {
        const GestureConfig cfg = defaultConfig();
        QVERIFY(!cfg.enabled);
        QVERIFY(cfg.naturalScroll);
        QCOMPARE(cfg.bindings.size(), 1);
        QCOMPARE(cfg.bindings.constFirst(),
                 (GestureBinding{PlacementMode::Scroll, GestureType::Swipe, 3, GestureDirection::AlongAxis,
                                 GestureAction::ScrollPanStrip}));

        // No 2-finger gesture is ever bound by default.
        for (const GestureBinding& b : cfg.bindings) {
            QVERIFY2(b.fingers >= 3, "2-finger gestures must remain unbound by default");
        }

        // Round-trip through QVariantMap preserves every field.
        const GestureConfig roundTrip = configFromVariantMap(configToVariantMap(cfg));
        QCOMPARE(roundTrip, cfg);

        // Non-numeric threshold strings fall back to defaults instead of clamping to minimum.
        const GestureConfig badThreshold =
            configFromVariantMap({{QStringLiteral("swipeThreshold"), QStringLiteral("bad")}});
        QCOMPARE(badThreshold.swipeThreshold, GestureConfig::DefaultSwipeThreshold);

        // Cross-mode actions, none actions, bool fingers, and invalid type/direction pairs are rejected.
        QVERIFY(!bindingFromVariantMap({{QStringLiteral("mode"), QStringLiteral("snap")},
                                        {QStringLiteral("gestureType"), QStringLiteral("swipe")},
                                        {QStringLiteral("fingers"), 3},
                                        {QStringLiteral("direction"), QStringLiteral("along_axis")},
                                        {QStringLiteral("action"), QStringLiteral("scroll.pan_strip")}})
                     .has_value());
        QVERIFY(!bindingFromVariantMap({{QStringLiteral("mode"), QStringLiteral("scroll")},
                                        {QStringLiteral("gestureType"), QStringLiteral("swipe")},
                                        {QStringLiteral("fingers"), true},
                                        {QStringLiteral("direction"), QStringLiteral("along_axis")},
                                        {QStringLiteral("action"), QStringLiteral("scroll.pan_strip")}})
                     .has_value());
        QVERIFY(!bindingFromVariantMap({{QStringLiteral("mode"), QStringLiteral("scroll")},
                                        {QStringLiteral("gestureType"), QStringLiteral("swipe")},
                                        {QStringLiteral("fingers"), QStringLiteral("3")},
                                        {QStringLiteral("direction"), QStringLiteral("along_axis")},
                                        {QStringLiteral("action"), QStringLiteral("scroll.pan_strip")}})
                     .has_value());
        QVERIFY(!bindingFromVariantMap({{QStringLiteral("mode"), QStringLiteral("scroll")},
                                        {QStringLiteral("gestureType"), QStringLiteral("swipe")},
                                        {QStringLiteral("fingers"), 3.5},
                                        {QStringLiteral("direction"), QStringLiteral("along_axis")},
                                        {QStringLiteral("action"), QStringLiteral("scroll.pan_strip")}})
                     .has_value());
        const auto exactDoubleFingers =
            bindingFromVariantMap({{QStringLiteral("mode"), QStringLiteral("scroll")},
                                   {QStringLiteral("gestureType"), QStringLiteral("swipe")},
                                   {QStringLiteral("fingers"), 3.0},
                                   {QStringLiteral("direction"), QStringLiteral("along_axis")},
                                   {QStringLiteral("action"), QStringLiteral("scroll.pan_strip")}});
        QVERIFY(exactDoubleFingers.has_value());
        QCOMPARE(exactDoubleFingers->fingers, 3);
        QVERIFY(!bindingFromVariantMap({{QStringLiteral("mode"), QStringLiteral("scroll")},
                                        {QStringLiteral("gestureType"), QStringLiteral("pinch")},
                                        {QStringLiteral("fingers"), 3},
                                        {QStringLiteral("direction"), QStringLiteral("left")},
                                        {QStringLiteral("action"), QStringLiteral("scroll.toggle_float")}})
                     .has_value());
        QVERIFY(!bindingFromVariantMap({{QStringLiteral("mode"), QStringLiteral("scroll")},
                                        {QStringLiteral("gestureType"), QStringLiteral("swipe")},
                                        {QStringLiteral("fingers"), 3},
                                        {QStringLiteral("direction"), QStringLiteral("along_axis")},
                                        {QStringLiteral("action"), QStringLiteral("none")}})
                     .has_value());

        // KWin 6 registers all 3-finger and 4-finger swipes (virtual desktop
        // switching and Overview) plus 3-finger pinches (desktop Zoom).
        QVERIFY(hasAnyKwinGestureConflict(cfg.bindings));

        for (const GestureDirection dir :
             {GestureDirection::Any, GestureDirection::Left, GestureDirection::Right, GestureDirection::Up,
              GestureDirection::Down, GestureDirection::AlongAxis, GestureDirection::PerpendicularAxis}) {
            QVERIFY(hasKwinGestureConflict(
                {PlacementMode::Scroll, GestureType::Swipe, 3, dir, GestureAction::ScrollPanStrip}));
            QVERIFY(hasKwinGestureConflict(
                {PlacementMode::Scroll, GestureType::Swipe, 4, dir, GestureAction::ScrollSwapColumn}));
            QVERIFY(!hasKwinGestureConflict(
                {PlacementMode::Scroll, GestureType::Swipe, 2, dir, GestureAction::ScrollPanStrip}));
            QVERIFY(!hasKwinGestureConflict(
                {PlacementMode::Scroll, GestureType::Swipe, 5, dir, GestureAction::ScrollPanStrip}));
            QVERIFY(!hasKwinGestureConflict({PlacementMode::Scroll, GestureType::Swipe, 3, dir, GestureAction::None}));
        }

        for (const GestureDirection dir : {GestureDirection::PinchIn, GestureDirection::PinchOut}) {
            QVERIFY(hasKwinGestureConflict(
                {PlacementMode::Scroll, GestureType::Pinch, 3, dir, GestureAction::ScrollCycleWidthNarrower}));
            QVERIFY(!hasKwinGestureConflict(
                {PlacementMode::Scroll, GestureType::Pinch, 2, dir, GestureAction::ScrollCycleWidthNarrower}));
            QVERIFY(!hasKwinGestureConflict(
                {PlacementMode::Scroll, GestureType::Pinch, 4, dir, GestureAction::ScrollCycleWidthNarrower}));
            QVERIFY(!hasKwinGestureConflict(
                {PlacementMode::Scroll, GestureType::Pinch, 5, dir, GestureAction::ScrollCycleWidthNarrower}));
            QVERIFY(!hasKwinGestureConflict({PlacementMode::Scroll, GestureType::Pinch, 3, dir, GestureAction::None}));
        }

        // Invalid mode/action pairs, invalid type/direction pairs, and hold gestures never report a KWin conflict.
        QVERIFY(!hasKwinGestureConflict(
            {PlacementMode::None, GestureType::Swipe, 3, GestureDirection::Left, GestureAction::ScrollPanStrip}));
        QVERIFY(!hasKwinGestureConflict(
            {PlacementMode::Snap, GestureType::Swipe, 3, GestureDirection::Left, GestureAction::ScrollPanStrip}));
        QVERIFY(!hasKwinGestureConflict(
            {PlacementMode::Scroll, GestureType::Pinch, 3, GestureDirection::Left, GestureAction::ScrollToggleFloat}));
        for (const int fingers : {2, 3, 4, 5}) {
            QVERIFY(!hasKwinGestureConflict({PlacementMode::Scroll, GestureType::Hold, fingers, GestureDirection::Any,
                                             GestureAction::ScrollToggleFloat}));
        }
    }

    void selectiveClaimPassesThroughTwoFingerAndUnboundAndSuppressed()
    {
        // Default config has gestures disabled -> never claims any gesture.
        GestureStateMachine sm;
        QVERIFY(!sm.beginSwipe(3, PlacementMode::Scroll, false));
        QVERIFY(!sm.beginSwipe(3, PlacementMode::Autotile, false));
        QVERIFY(!sm.beginSwipe(3, PlacementMode::Snap, false));

        GestureConfig enabledCfg = defaultConfig();
        enabledCfg.enabled = true;
        sm.setConfig(enabledCfg);

        // 2-finger swipe in every mode -> never claimed.
        QVERIFY(!sm.beginSwipe(2, PlacementMode::Scroll, false));
        QVERIFY(!sm.beginSwipe(2, PlacementMode::Autotile, false));
        QVERIFY(!sm.beginSwipe(2, PlacementMode::Snap, false));

        // Autotile and Snap are unbound by default -> never claimed.
        QVERIFY(!sm.beginSwipe(3, PlacementMode::Autotile, false));
        QVERIFY(!sm.beginSwipe(3, PlacementMode::Snap, false));

        // 4-finger swipe is unbound by default -> never claimed.
        QVERIFY(!sm.beginSwipe(4, PlacementMode::Scroll, false));
        QVERIFY(!sm.beginSwipe(4, PlacementMode::Autotile, false));
        QVERIFY(!sm.beginSwipe(4, PlacementMode::Snap, false));

        // 3-finger pinch is unbound by default -> never claimed.
        QVERIFY(!sm.beginPinch(3, PlacementMode::Scroll));

        // Suppressed (lock screen, active drag, fullscreen bypass) -> never claimed.
        QVERIFY(!sm.beginSwipe(3, PlacementMode::Scroll, false, /*suppressed=*/true));

        // Master toggle off -> never claimed.
        GestureConfig off = enabledCfg;
        off.enabled = false;
        sm.setConfig(off);
        QVERIFY(!sm.beginSwipe(3, PlacementMode::Scroll, false));
    }

    void scrollingContinuousPanTracksAndSettlesAndCancels()
    {
        GestureConfig cfg = defaultConfig();
        cfg.enabled = true;
        GestureStateMachine sm;
        sm.setConfig(cfg);
        QVERIFY(sm.beginSwipe(3, PlacementMode::Scroll, /*stripVertical=*/false));

        // Inside deadzone: claimed, not locked yet, 0 pan delta.
        const SwipeUpdate u0 = sm.updateSwipe(-5.0, 1.0, 0.016);
        QVERIFY(u0.claimed);
        QVERIFY(!u0.axisLocked);
        QCOMPARE(u0.panDeltaPx, 0.0);

        // Past deadzone horizontally -> locks to continuous strip pan.
        // Natural scroll ON: dragging left (dx < 0) increases strip offset (+panDeltaPx).
        const SwipeUpdate u1 = sm.updateSwipe(-20.0, 0.0, 0.016);
        QVERIFY(u1.claimed);
        QVERIFY(u1.axisLocked);
        QVERIFY(u1.continuousPan);
        QCOMPARE(u1.totalPanPx, 25.0);
        QVERIFY(u1.velocityPxPerSec > 0.0);

        const SwipeUpdate u2 = sm.updateSwipe(-35.0, 2.0, 0.016);
        QVERIFY(u2.claimed);
        QVERIFY(u2.continuousPan);
        QCOMPARE(u2.panDeltaPx, 35.0);
        QCOMPARE(u2.totalPanPx, 60.0);

        const GestureOutcome commit = sm.endSwipe();
        QCOMPARE(commit.kind, OutcomeKind::CommitScrollPan);
        QCOMPARE(commit.action, GestureAction::ScrollPanStrip);
        QCOMPARE(commit.totalPanPx, 60.0);
        QVERIFY(commit.velocityPxPerSec > 0.0);
        QVERIFY(!sm.isActive());

        // Perpendicular 3-finger swipe in Scrolling is unbound by default -> releases claim!
        QVERIFY(sm.beginSwipe(3, PlacementMode::Scroll, /*stripVertical=*/false));
        const SwipeUpdate perp = sm.updateSwipe(1.0, 25.0, 0.016);
        QVERIFY(!perp.claimed);
        QVERIFY(!sm.isActive());

        // Cancel during continuous pan returns CancelScrollPan so compositor reverts offset.
        QVERIFY(sm.beginSwipe(3, PlacementMode::Scroll, /*stripVertical=*/false));
        QVERIFY(sm.updateSwipe(-30.0, 0.0, 0.016).continuousPan);
        const GestureOutcome cancelled = sm.cancel();
        QCOMPARE(cancelled.kind, OutcomeKind::CancelScrollPan);
        QVERIFY(!sm.isActive());
    }

    void discreteSwipeThresholdAndCancelAcrossAutotileAndSnap()
    {
        GestureConfig cfg = defaultConfig();
        cfg.enabled = true;
        cfg.bindings.append(
            {PlacementMode::Autotile, GestureType::Swipe, 3, GestureDirection::Any, GestureAction::TileFocusDirection});
        cfg.bindings.append(
            {PlacementMode::Snap, GestureType::Swipe, 3, GestureDirection::Any, GestureAction::SnapFocusDirection});

        GestureStateMachine sm;
        sm.setConfig(cfg);
        // Autotile 3-finger right swipe past threshold triggers TileFocusDirection(Right).
        QVERIFY(sm.beginSwipe(3, PlacementMode::Autotile, false));
        QVERIFY(!sm.updateSwipe(20.0, 0.0, 0.016).thresholdCrossed);
        QVERIFY(sm.updateSwipe(70.0, 0.0, 0.016).thresholdCrossed);
        const GestureOutcome tileOut = sm.endSwipe();
        QCOMPARE(tileOut.kind, OutcomeKind::TriggerAction);
        QCOMPARE(tileOut.action, GestureAction::TileFocusDirection);
        QCOMPARE(tileOut.resolvedDirection, GestureDirection::Right);

        // Below threshold -> no trigger on end.
        QVERIFY(sm.beginSwipe(3, PlacementMode::Snap, false));
        QVERIFY(!sm.updateSwipe(-40.0, 0.0, 0.016).thresholdCrossed);
        QCOMPARE(sm.endSwipe().kind, OutcomeKind::None);

        // Past threshold then cancelled -> aborts action cleanly.
        QVERIFY(sm.beginSwipe(3, PlacementMode::Snap, false));
        QVERIFY(sm.updateSwipe(0.0, -90.0, 0.016).thresholdCrossed);
        QCOMPARE(sm.cancel().kind, OutcomeKind::None);
        QCOMPARE(sm.endSwipe().kind, OutcomeKind::None);
    }

    void pinchBindingTriggersInAndOutAndHonorsCancel()
    {
        GestureConfig cfg = defaultConfig();
        cfg.enabled = true;
        cfg.bindings.append({PlacementMode::Scroll, GestureType::Pinch, 3, GestureDirection::PinchIn,
                             GestureAction::ScrollCycleWidthNarrower});
        cfg.bindings.append({PlacementMode::Scroll, GestureType::Pinch, 3, GestureDirection::PinchOut,
                             GestureAction::ScrollCycleWidthWider});

        GestureStateMachine sm;
        sm.setConfig(cfg);
        QVERIFY(sm.beginPinch(3, PlacementMode::Scroll));
        QVERIFY(!sm.updatePinch(0.90));
        QVERIFY(sm.updatePinch(0.70));
        const GestureOutcome inOut = sm.endPinch();
        QCOMPARE(inOut.kind, OutcomeKind::TriggerAction);
        QCOMPARE(inOut.action, GestureAction::ScrollCycleWidthNarrower);
        QCOMPARE(inOut.resolvedDirection, GestureDirection::PinchIn);

        QVERIFY(sm.beginPinch(3, PlacementMode::Scroll));
        QVERIFY(sm.updatePinch(1.30));
        const GestureOutcome outOut = sm.endPinch();
        QCOMPARE(outOut.kind, OutcomeKind::TriggerAction);
        QCOMPARE(outOut.action, GestureAction::ScrollCycleWidthWider);
        QCOMPARE(outOut.resolvedDirection, GestureDirection::PinchOut);

        // Cancel during pinch aborts the action cleanly.
        QVERIFY(sm.beginPinch(3, PlacementMode::Scroll));
        QVERIFY(sm.updatePinch(0.70));
        QCOMPARE(sm.cancel().kind, OutcomeKind::None);
        QCOMPARE(sm.endPinch().kind, OutcomeKind::None);
    }

    void naturalScrollPolarityVerticalStripReversalAndHold()
    {
        // Turning naturalScroll off inverts continuous pan sign, but discrete swipes still follow finger direction.
        GestureConfig cfg = defaultConfig();
        cfg.enabled = true;
        cfg.naturalScroll = false;
        cfg.bindings.append(
            {PlacementMode::Autotile, GestureType::Swipe, 3, GestureDirection::Any, GestureAction::TileFocusDirection});
        cfg.bindings.append(
            {PlacementMode::Scroll, GestureType::Hold, 3, GestureDirection::Any, GestureAction::ScrollToggleFloat});

        GestureStateMachine sm;
        sm.setConfig(cfg);

        // Continuous pan on a vertical strip tracks dy with inverted sign when naturalScroll is false.
        QVERIFY(sm.beginSwipe(3, PlacementMode::Scroll, /*stripVertical=*/true));
        const SwipeUpdate vPan = sm.updateSwipe(1.0, -30.0, 0.016);
        QVERIFY(vPan.claimed);
        QVERIFY(vPan.continuousPan);
        QCOMPARE(vPan.totalPanPx, -30.0);
        QCOMPARE(sm.endSwipe().kind, OutcomeKind::CommitScrollPan);

        // Discrete swipe right still resolves Right even with naturalScroll = false.
        QVERIFY(sm.beginSwipe(3, PlacementMode::Autotile, /*stripVertical=*/true));
        QVERIFY(sm.updateSwipe(90.0, 0.0, 0.016).thresholdCrossed);
        const GestureOutcome disc = sm.endSwipe();
        QCOMPARE(disc.kind, OutcomeKind::TriggerAction);
        QCOMPARE(disc.resolvedDirection, GestureDirection::Right);

        // Reversing onto an unbound opposite direction clears thresholdCrossed and does not fire the original action.
        GestureConfig rightOnly = defaultConfig();
        rightOnly.enabled = true;
        rightOnly.bindings = {
            {PlacementMode::Snap, GestureType::Swipe, 3, GestureDirection::Right, GestureAction::SnapFocusDirection}};
        sm.setConfig(rightOnly);
        QVERIFY(sm.beginSwipe(3, PlacementMode::Snap, false));
        QVERIFY(!sm.updateSwipe(20.0, 0.0, 0.016).thresholdCrossed);
        QVERIFY(!sm.updateSwipe(-140.0, 0.0, 0.016).thresholdCrossed);
        QCOMPARE(sm.endSwipe().kind, OutcomeKind::None);

        // Hold gesture triggers and honors cancel without leaving m_active stuck on refusal.
        sm.setConfig(cfg);
        QVERIFY(!sm.beginHold(4, PlacementMode::Scroll));
        QVERIFY(!sm.isActive());
        QVERIFY(sm.beginHold(3, PlacementMode::Scroll));
        const GestureOutcome holdOut = sm.endHold();
        QCOMPARE(holdOut.kind, OutcomeKind::TriggerAction);
        QCOMPARE(holdOut.action, GestureAction::ScrollToggleFloat);

        QVERIFY(sm.beginHold(3, PlacementMode::Scroll));
        QCOMPARE(sm.cancel().kind, OutcomeKind::None);
        QCOMPARE(sm.endHold().kind, OutcomeKind::None);
    }

    void scrollPanLandingPreservesMomentumAndClamps()
    {
        const QVector<int> snaps{0, 600, 1200, 1800};
        // Slow drag 180 px from 0 -> snaps back to nearest (0).
        QCOMPARE(computeScrollPanLanding(0.0, 180.0, 20.0, snaps, 0, 1800), 0);
        // Fast forward flick 180 px with +1200 px/s -> lands on next column (600).
        QCOMPARE(computeScrollPanLanding(0.0, 180.0, 1200.0, snaps, 0, 1800), 600);
        // Drag past end clamps cleanly to maxOffsetPx.
        QCOMPARE(computeScrollPanLanding(1800.0, 400.0, 900.0, snaps, 0, 1800), 1800);
        // Drag before start clamps cleanly to minOffsetPx.
        QCOMPARE(computeScrollPanLanding(0.0, -300.0, -900.0, snaps, 0, 1800), 0);
    }
};

QTEST_MAIN(TestTouchpadGestures)
#include "test_touchpad_gestures.moc"
