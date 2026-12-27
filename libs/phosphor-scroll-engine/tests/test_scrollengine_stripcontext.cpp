// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Strip IDENTITY across the daemon/compositor seam
// (docs/strip-identity-seam-plan.md): which strip a screen is currently
// showing, how that answer is announced, and the forced batch that rides the
// same transitions.
//
// Its own file rather than more of the smoke suite, per that file's stated
// rule that a new concern takes a sibling. This is one: it has its own signal
// (stripContextChanged), its own engine state (the announced-epoch memo and
// the force-emit arm), and a consumer that is not the geometry pipeline.
//
// The two halves are tested together because they fail together. A switch onto
// a strip nobody touched moves no rect, so the geometry batch is suppressed by
// the emit-on-change gate and the compositor is never told the strip under it
// was replaced. The announcement exists to say so, and the force-emit exists so
// the batch that repopulates the state actually arrives.

#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorScrollEngine/ScrollEngine.h>

#include "scrollstriptestutils.h"
#include "scrollstubtracking.h"

#include <QCoreApplication>
#include <QSignalSpy>
#include <QtTest>

#include <algorithm>

using namespace PhosphorScrollEngine;
using ScrollTestUtils::defaultScreenRect;
using ScrollTestUtils::GeometryFn;
using ScrollTestUtils::makeProviderEngine;

namespace {

/// One window is on all desktops and alone on the screen. The screen shows desktop 2 with the strip of desktop 1.
struct PinnedScreen
{
    const QString screen = QStringLiteral("S1");
    const QString both = QStringLiteral("app|sticky");
    const QString second = QStringLiteral("app|second");
    QObject owner;
    PhosphorEngine::WindowRegistry* const windows = new PhosphorEngine::WindowRegistry(&owner);
    ScrollTestUtils::StubWindowTracking* const tracking = new ScrollTestUtils::StubWindowTracking(&owner);
    ScrollEngine* const engine = makeProviderEngine(&owner, {screen}, {}, {}, tracking);
    QHash<QString, PhosphorEngine::DesktopSpan> spans;
    PhosphorEngine::StickyWindowHandling handling;

    explicit PinnedScreen(
        const QString& activity = QString(),
        PhosphorEngine::StickyWindowHandling handling = PhosphorEngine::StickyWindowHandling::TreatAsNormal)
        : handling(handling)
    {
        engine->setWindowRegistry(windows);
        tracking->stickyWindows = {both};
        engine->setCurrentActivity(activity);
        engine->setCurrentDesktopForScreen(screen, 1);
        giveOverrides(1);
        report(both, {});
        engine->windowOpened(both, screen, 0, 0);
        QCoreApplication::processEvents();
        switchTo(2);
    }

    /// No desktop or no activity: on all of them.
    void report(const QString& windowId, const QSet<int>& desktops, const QString& activity = QString())
    {
        PhosphorEngine::DesktopSpan span;
        span.known = true;
        span.sticky = desktops.isEmpty();
        span.desktops = desktops;
        span.activity = activity;
        spans.insert(windowId, span);
        QList<int> sorted(desktops.cbegin(), desktops.cend());
        std::ranges::sort(sorted);
        PhosphorEngine::WindowMetadata metadata;
        metadata.appId = QStringLiteral("app");
        metadata.isSticky = span.sticky;
        metadata.activity = activity;
        metadata.virtualDesktop = sorted.value(0);
        if (sorted.size() > 1) {
            metadata.virtualDesktops = sorted;
        }
        windows->upsert(windowId.section(QLatin1Char('|'), 1), metadata);
    }

    void openSecond(const QSet<int>& desktops)
    {
        QCOMPARE(engine->stickyPinnedDesktopForScreen(screen), 1);
        report(second, desktops);
        engine->windowOpened(second, screen, 0, 0);
        QCoreApplication::processEvents();
    }

    /// The host gives the overrides of the desktop that shows. The strip of desktop 2 is vertical.
    void giveOverrides(int desktop)
    {
        engine->applyPerScreenConfig(screen,
                                     {{ScrollPerScreenKeys::stripAxis(), desktop == 2 ? 2 : 1},
                                      {ScrollPerScreenKeys::stickyWindowHandling(), static_cast<int>(handling)}});
    }

    /// The steps of a host at a switch.
    void switchTo(int desktop, bool isScrolling = true)
    {
        const PhosphorEngine::StickyPredicate sticky = [this](const QString& windowId) {
            return spans.value(windowId).sticky;
        };
        engine->updateStickyScreenPins(sticky, PhosphorEngine::StickyPinPhase::Acquire);
        engine->setCurrentDesktopForScreen(screen, desktop);
        engine->updateStickyScreenPins(sticky, PhosphorEngine::StickyPinPhase::Release);
        engine->setActiveScreens(isScrolling ? QSet<QString>{screen} : QSet<QString>{});
        if (isScrolling) {
            giveOverrides(desktop);
        }
        engine->reconcileDesktopMemberships(screen, [this](const QString& windowId) {
            return spans.value(windowId);
        });
        QCoreApplication::processEvents();
    }
};

} // namespace

class TestScrollEngineStripContext : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        AX_GUARD_SUITE();
    }

    void desktopSwitchBackEmitsEvenWhenNoRectMoved();
    void backgroundFocusReportForcesTheReturnBatch();
    void backgroundFocusThatMovesTheFocusForcesTheReturnBatch();
    void backgroundFocusArmIsDroppedWhenTheScreenLeavesTheSet();
    void backgroundFocusArmIsScopedToItsOwnScreen();
    void identicalSetRePushWithoutASwitchStaysSuppressed();
    void stripContextIsAnnouncedOnDesktopSwitch();
    void changedSetSwitchStillAnnouncesTheStayingScreen();
    void stripContextIsReAnnouncedAfterAScreenLeavesTheSet();
    void stripContextRePushAnnouncesNothing();
    void unpinMigratesOntoTheDesktopBeingEnteredNotTheOneBeingLeft();
    void allStickyScreenIsNotPinnedWhenAnotherDesktopHasAStrip();
    void aStickyWindowGetsAColumnOnEveryDesktopItSpans();
    void aSpanWindowJoinsOnlyTheDesktopsItCovers();
    void announcedStripEpochsMatchTheAnnouncements();
    void aStickyWindowKeepsTheAppliedRectOfEachDesktop();
    void pinThatEnds_givesAWindowItsDesktop_data();
    void pinThatEnds_givesAWindowItsDesktop();
    void pinThatEnds_copiesNoStickyWindowThatTheSettingKeepsOut();
    void pinThatEnds_leavesOtherActivitiesAlone();
    void pinThatEnds_countsTheWindowsOfTheCopy_data();
    void pinThatEnds_countsTheWindowsOfTheCopy();
    void pinThatEnds_leavesNoOldColumnsThatWait();
    void theTilesOfAStripHaveTheirOwnPlaces();
    void theTilesOfAHiddenStripAreThoseOfTheSwitch_data();
    void theTilesOfAHiddenStripAreThoseOfTheSwitch();
    void theTilesOfAHiddenStripLeaveWindowsOut_data();
    void theTilesOfAHiddenStripLeaveWindowsOut();
};

namespace {
// Whether @p windowId holds a place on @p desktop of @p screenId, asked
// through the public API: heldKeyForWindow resolves a window's PRIMARY
// membership, which is the one in the context its screen is showing, so
// switching to a desktop and asking makes the answer specific to it.
bool holdsPlaceOn(ScrollEngine* engine, const QString& screenId, int desktop, const QString& windowId)
{
    engine->setCurrentDesktopForScreen(screenId, desktop);
    const auto held = engine->heldKeyForWindow(windowId);
    return held && held->screenId == screenId && held->desktop == desktop;
}
} // namespace

void TestScrollEngineStripContext::desktopSwitchBackEmitsEvenWhenNoRectMoved()
{
    // Returning to a desktop whose strip nobody touched emitted NOTHING: every
    // resolved rect equaled the applied baseline, so applyLayout's
    // emit-on-change gate suppressed the batch. But that baseline belongs to
    // the strip that was current BEFORE the switch, so "nothing moved" was
    // never evidence about what is on screen now — and the compositor, whose
    // per-window strip state is not keyed by desktop, went on describing the
    // strip it had been showing. The first scroll verb after the return then
    // appeared to do nothing.
    QObject owner;
    // A provider engine, not makeEngine: applyLayout bails at its work-area
    // guard long before the emit gate without one, so a bare fixture asserts
    // nothing about emitting and passes or fails for the wrong reason.
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    ScrollEngine* engine = makeProviderEngine(&owner, {QStringLiteral("S1")}, geometry, geometry);
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 1);
    engine->windowOpened(QStringLiteral("app|a"), QStringLiteral("S1"), 0, 0);
    engine->windowOpened(QStringLiteral("app|b"), QStringLiteral("S1"), 0, 0);
    QCoreApplication::processEvents();

    // Away and back with the strip untouched in between. Nothing here moves a
    // rect on desktop 1, which is the whole point: the pre-fix engine had
    // nothing to say and said nothing.
    //
    // The away desktop is POPULATED for the same reason the sibling tests
    // populate theirs: an empty destination takes applyLayout's empty-resolve
    // bail, which clears the view baseline, and the return would then have
    // something changed to report through the ordinary emit-on-change gate.
    // The force arm this test exists to pin would not be what carried it.
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 2);
    engine->setActiveScreens({QStringLiteral("S1")});
    engine->windowOpened(QStringLiteral("app|d2"), QStringLiteral("S1"), 0, 0);
    QCoreApplication::processEvents();

    QSignalSpy tiledSpy(engine, &ScrollEngine::windowsTiled);
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 1);
    engine->setActiveScreens({QStringLiteral("S1")});
    QCoreApplication::processEvents();

    QVERIFY2(tiledSpy.count() > 0, "switching back to an untouched strip must still emit a batch");
    // The batch has to carry the strip, not merely be non-empty: an emission
    // naming no window would satisfy a count check while telling the
    // compositor nothing about which columns it is now showing.
    bool sawWindow = false;
    for (const auto& emission : std::as_const(tiledSpy)) {
        const QJsonArray batch = QJsonDocument::fromJson(emission.at(0).toString().toUtf8()).array();
        for (const QJsonValue& v : batch) {
            const QString id = v.toObject().value(QLatin1String("windowId")).toString();
            if (id == QStringLiteral("app|a") || id == QStringLiteral("app|b")) {
                sawWindow = true;
            }
        }
    }
    QVERIFY2(sawWindow, "the switch-back batch must name the strip's windows");
}
void TestScrollEngineStripContext::backgroundFocusReportForcesTheReturnBatch()
{
    // Activating a window that lives on another desktop (a taskbar click)
    // can land the focus report while the engine's context for the screen
    // still resolves the desktop being LEFT. The strip's focus and anchor
    // move in the background state, but no geometry batch may be emitted for
    // a context that is not on screen — so the report's centering has to
    // ride the desktop return. The screen-keyed force flag is not a safe
    // carrier for that (any interleaved pass can spend it); the pending
    // focus emit is keyed to the context and is consumed only by a pass that
    // runs with that context current.
    QObject owner;
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    ScrollEngine* engine = makeProviderEngine(&owner, {QStringLiteral("S1")}, geometry, geometry);
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 1);
    engine->windowOpened(QStringLiteral("app|a"), QStringLiteral("S1"), 0, 0);
    engine->windowOpened(QStringLiteral("app|b"), QStringLiteral("S1"), 0, 0);
    QCoreApplication::processEvents();
    // Make app|a the ACTIVE window of desktop 1's strip before leaving, so the
    // background report below genuinely re-activates the active window. Without
    // this the last window opened is the active one, the report moves the focus
    // instead, and the test silently drives the mutate arm rather than the
    // refusal it is written to cover — which is exactly what it used to do.
    engine->windowFocused(QStringLiteral("app|a"), QStringLiteral("S1"));
    QCoreApplication::processEvents();

    // Away, with the destination populated so the return leg cannot lean on
    // the empty-resolve bail resetting the baseline (same reasoning as the
    // changed-set test below).
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 2);
    engine->setActiveScreens({QStringLiteral("S1")});
    engine->windowOpened(QStringLiteral("app|c"), QStringLiteral("S1"), 0, 0);
    QCoreApplication::processEvents();

    // The activation report for desktop 1's window arrives BEFORE the
    // engine hears about the switch back — the ordering a taskbar click
    // produces when KWin activates first and switches second. app|a is the
    // window the strip already calls active, so the report is refused by
    // every focus test; the pending emit is what it must still arm.
    //
    // Watched from BEFORE the report, not just after the return: the contract
    // has two halves, and a spy created afterwards can only see one of them. An
    // engine that answered the report by emitting desktop 1's geometry there
    // and then — leaking a batch for a strip that is not on screen, which is
    // the failure the context key exists to prevent — would satisfy every
    // assertion below while breaking the rule this test names.
    QSignalSpy duringBackgroundSpy(engine, &ScrollEngine::windowsTiled);
    engine->windowFocused(QStringLiteral("app|a"), QStringLiteral("S1"));
    QCoreApplication::processEvents();
    QCOMPARE(duringBackgroundSpy.count(), 0);

    // Desktop switch then a plain retile, NOT a set re-push. setActiveScreens
    // announces the strip context and arms the force flag on its own, so a
    // return routed through it emits whether or not the report armed anything
    // — this test would pass with the whole pending mechanism deleted. Moving
    // the context and retiling leaves the promoted arm as the only carrier.
    QSignalSpy tiledSpy(engine, &ScrollEngine::windowsTiled);
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 1);
    engine->retile(QStringLiteral("S1"));
    QCoreApplication::processEvents();

    QVERIFY2(tiledSpy.count() > 0, "the return after a background focus report must emit a batch");
    bool sawWindow = false;
    for (const auto& emission : std::as_const(tiledSpy)) {
        const QJsonArray batch = QJsonDocument::fromJson(emission.at(0).toString().toUtf8()).array();
        for (const QJsonValue& v : batch) {
            const QString id = v.toObject().value(QLatin1String("windowId")).toString();
            if (id == QStringLiteral("app|a")) {
                sawWindow = true;
            }
        }
    }
    QVERIFY2(sawWindow, "the return batch must re-assert the focused window's geometry");

    // The pending arm must be SPENT by that return, not linger. A second
    // retile with nothing new to say stays suppressed by the emit-on-change
    // gate; an arm that survived its promotion would force a batch here too.
    // Another retile rather than a set re-push, because the context has moved
    // since the last push and setActiveScreens would legitimately announce and
    // force a batch of its own, which says nothing about the arm.
    QSignalSpy afterSpy(engine, &ScrollEngine::windowsTiled);
    engine->retile(QStringLiteral("S1"));
    QCoreApplication::processEvents();
    QCOMPARE(afterSpy.count(), 0);
}
void TestScrollEngineStripContext::backgroundFocusThatMovesTheFocusForcesTheReturnBatch()
{
    // The sibling above drives the REFUSED arm: it re-activates the window the
    // strip already calls active, so windowFocused takes its early return and
    // the pending emit is armed from there. This drives the other arm — the
    // report actually MOVES the strip's focus and anchor in the background
    // state, which is the ordinary taskbar click onto a window that is not the
    // one that was last active there.
    //
    // Both arms have to arm the pending emit, and only this test says so for
    // the mutate path: without it that insert could be deleted and the whole
    // suite would stay green.
    QObject owner;
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    ScrollEngine* engine = makeProviderEngine(&owner, {QStringLiteral("S1")}, geometry, geometry);
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 1);
    engine->windowOpened(QStringLiteral("app|a"), QStringLiteral("S1"), 0, 0);
    engine->windowOpened(QStringLiteral("app|b"), QStringLiteral("S1"), 0, 0);
    QCoreApplication::processEvents();
    // Leave app|a active, so the report for app|b below genuinely moves focus.
    engine->windowFocused(QStringLiteral("app|a"), QStringLiteral("S1"));
    QCoreApplication::processEvents();

    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 2);
    engine->setActiveScreens({QStringLiteral("S1")});
    engine->windowOpened(QStringLiteral("app|c"), QStringLiteral("S1"), 0, 0);
    QCoreApplication::processEvents();

    QSignalSpy duringBackgroundSpy(engine, &ScrollEngine::windowsTiled);
    engine->windowFocused(QStringLiteral("app|b"), QStringLiteral("S1"));
    QCoreApplication::processEvents();
    QCOMPARE(duringBackgroundSpy.count(), 0);

    // The return WITHOUT a set re-push, then a plain retile. That routing is
    // the whole point of the assertion: setActiveScreens announces the strip
    // context and arms the force flag by itself, so a return through it proves
    // nothing about the pending arm — the announce carries the batch either
    // way. Switching the desktop moves the context without retiling, and the
    // retile then runs with desktop 1 current and every rect equal to the
    // baseline (both windows were already visible, so moving the focus between
    // them shifts nothing). The promoted pending emit is the only thing that
    // can force a batch out of that pass.
    QSignalSpy tiledSpy(engine, &ScrollEngine::windowsTiled);
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 1);
    engine->retile(QStringLiteral("S1"));
    QCoreApplication::processEvents();

    QVERIFY2(tiledSpy.count() > 0, "the return after a focus-moving background report must emit a batch");
    bool sawWindow = false;
    for (const auto& emission : std::as_const(tiledSpy)) {
        const QJsonArray batch = QJsonDocument::fromJson(emission.at(0).toString().toUtf8()).array();
        for (const QJsonValue& v : batch) {
            if (v.toObject().value(QLatin1String("windowId")).toString() == QStringLiteral("app|b")) {
                sawWindow = true;
            }
        }
    }
    QVERIFY2(sawWindow, "the return batch must re-assert the newly focused window's geometry");
}

void TestScrollEngineStripContext::backgroundFocusArmIsDroppedWhenTheScreenLeavesTheSet()
{
    // A pending arm is context-scoped state, so it must not outlive the screen
    // leaving the scrolling set. If it did, the screen re-entering later — on a
    // DIFFERENT desktop — could still find the stale entry and force a batch
    // for a strip nobody asked about.
    QObject owner;
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    ScrollEngine* engine = makeProviderEngine(&owner, {QStringLiteral("S1")}, geometry, geometry);
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 1);
    engine->windowOpened(QStringLiteral("app|a"), QStringLiteral("S1"), 0, 0);
    engine->windowOpened(QStringLiteral("app|b"), QStringLiteral("S1"), 0, 0);
    QCoreApplication::processEvents();

    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 2);
    engine->setActiveScreens({QStringLiteral("S1")});
    engine->windowOpened(QStringLiteral("app|c"), QStringLiteral("S1"), 0, 0);
    QCoreApplication::processEvents();

    // Arm the pending emit for desktop 1, then drop the screen entirely.
    engine->windowFocused(QStringLiteral("app|a"), QStringLiteral("S1"));
    QCoreApplication::processEvents();
    engine->setActiveScreens({});
    QCoreApplication::processEvents();

    // Re-enter on desktop 2, the context the arm does NOT name. The re-entry
    // announcement legitimately forces its own batch, so the assertion is about
    // WHICH strip is described: nothing here may re-assert desktop 1's windows.
    QSignalSpy tiledSpy(engine, &ScrollEngine::windowsTiled);
    engine->setActiveScreens({QStringLiteral("S1")});
    QCoreApplication::processEvents();
    for (const auto& emission : std::as_const(tiledSpy)) {
        const QJsonArray batch = QJsonDocument::fromJson(emission.at(0).toString().toUtf8()).array();
        for (const QJsonValue& v : batch) {
            const QString id = v.toObject().value(QLatin1String("windowId")).toString();
            QVERIFY2(id != QStringLiteral("app|a") && id != QStringLiteral("app|b"),
                     "a pending arm for a screen that left the set must not describe its old desktop's strip");
        }
    }
}

void TestScrollEngineStripContext::backgroundFocusArmIsScopedToItsOwnScreen()
{
    // The arm is keyed by the whole context, screen included, so a report on S1
    // must not force a batch out of S2's pass. With a screen-only key — or with
    // two screens whose keys collided on the desktop number alone — S2's retile
    // would spend an arm it never earned and re-assert its strip for no reason.
    QObject owner;
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    ScrollEngine* engine = makeProviderEngine(&owner, {QStringLiteral("S1"), QStringLiteral("S2")}, geometry, geometry);
    // Both screens on the SAME desktop number, so a key that dropped the screen
    // dimension would compare equal across them.
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 1);
    engine->setCurrentDesktopForScreen(QStringLiteral("S2"), 1);
    engine->windowOpened(QStringLiteral("app|a1"), QStringLiteral("S1"), 0, 0);
    engine->windowOpened(QStringLiteral("app|b1"), QStringLiteral("S1"), 0, 0);
    engine->windowOpened(QStringLiteral("app|a2"), QStringLiteral("S2"), 0, 0);
    QCoreApplication::processEvents();
    engine->windowFocused(QStringLiteral("app|a1"), QStringLiteral("S1"));
    QCoreApplication::processEvents();

    // S1 alone goes away and takes a background focus report; S2 never leaves
    // desktop 1.
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 2);
    engine->setActiveScreens({QStringLiteral("S1"), QStringLiteral("S2")});
    engine->windowOpened(QStringLiteral("app|c1"), QStringLiteral("S1"), 0, 0);
    QCoreApplication::processEvents();
    engine->windowFocused(QStringLiteral("app|a1"), QStringLiteral("S1"));
    QCoreApplication::processEvents();

    // S2 retiles with nothing of its own changed. The arm belongs to S1's
    // desktop-1 context, so this pass must stay suppressed.
    QSignalSpy s2Spy(engine, &ScrollEngine::windowsTiled);
    engine->retile(QStringLiteral("S2"));
    QCoreApplication::processEvents();
    QCOMPARE(s2Spy.count(), 0);

    // And S1's own return still gets it, so the scoping did not simply lose it.
    QSignalSpy s1Spy(engine, &ScrollEngine::windowsTiled);
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 1);
    engine->retile(QStringLiteral("S1"));
    QCoreApplication::processEvents();
    QVERIFY2(s1Spy.count() > 0, "the screen that armed the pending emit must still get its forced batch");
}

void TestScrollEngineStripContext::identicalSetRePushWithoutASwitchStaysSuppressed()
{
    // The negative control for the test above, and the reason the force is
    // armed from the desktop-switch flag rather than from setActiveScreens
    // itself. updateEngineScreens re-derives and re-pushes the same set
    // routinely; if THAT forced an emit, the emit-on-change gate would be
    // effectively disabled and every redundant re-push would re-feed the
    // compositor a full batch. A fix for the switch case that also passed this
    // by emitting unconditionally would be a performance regression wearing a
    // green test.
    QObject owner;
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    ScrollEngine* engine = makeProviderEngine(&owner, {QStringLiteral("S1")}, geometry, geometry);
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 1);
    engine->windowOpened(QStringLiteral("app|a"), QStringLiteral("S1"), 0, 0);
    QCoreApplication::processEvents();

    QSignalSpy tiledSpy(engine, &ScrollEngine::windowsTiled);
    engine->setActiveScreens({QStringLiteral("S1")}); // same set, no context change
    QCoreApplication::processEvents();
    QCOMPARE(tiledSpy.count(), 0);
}
void TestScrollEngineStripContext::stripContextIsAnnouncedOnDesktopSwitch()
{
    // Strip identity has to reach the compositor on a channel of its own.
    // Carried as a field on the geometry batch it would be silent in exactly
    // the case that matters, because applyLayout emits on change only and a
    // switch onto an untouched strip moves no rect.
    QObject owner;
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    ScrollEngine* engine = makeProviderEngine(&owner, {QStringLiteral("S1")}, geometry, geometry);
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 1);
    engine->windowOpened(QStringLiteral("app|a"), QStringLiteral("S1"), 0, 0);
    QCoreApplication::processEvents();

    QSignalSpy ctxSpy(engine, &ScrollEngine::stripContextChanged);
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 2);
    engine->setActiveScreens({QStringLiteral("S1")});
    QCoreApplication::processEvents();
    QCOMPARE(ctxSpy.count(), 1);
    QCOMPARE(ctxSpy.at(0).at(0).toString(), QStringLiteral("S1"));
    const QString epochD2 = ctxSpy.at(0).at(1).toString();
    QVERIFY(!epochD2.isEmpty());

    // Back to desktop 1: a DIFFERENT strip, so a different epoch. Comparing
    // the two values is the only thing a consumer may do with them, so it is
    // the only thing asserted here.
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 1);
    engine->setActiveScreens({QStringLiteral("S1")});
    QCoreApplication::processEvents();
    QCOMPARE(ctxSpy.count(), 2);
    QVERIFY2(ctxSpy.at(1).at(1).toString() != epochD2, "each desktop's strip must carry its own epoch");
}
void TestScrollEngineStripContext::changedSetSwitchStillAnnouncesTheStayingScreen()
{
    // The shape per-context modes actually take. A desktop switch does not
    // only move contexts, it can change WHICH screens are scrolling: one
    // monitor's new desktop is tiling, so it leaves the set, and the push that
    // carries the switch is a set CHANGE rather than an identical-set re-push.
    //
    // The screen that stayed scrolling has still had its strip replaced, and
    // it is the one nothing was watching: the changed-set path announced only
    // for screens being ADDED, so a stayer got no announcement, and it armed
    // no force-emit either, so its batch was suppressed by the emit-on-change
    // gate comparing against the outgoing strip's baseline. Both halves are
    // asserted here, because either alone leaves the compositor painting the
    // previous strip's state.
    QObject owner;
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    ScrollEngine* engine = makeProviderEngine(&owner, {QStringLiteral("S1"), QStringLiteral("S2")}, geometry, geometry);
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 1);
    engine->setCurrentDesktopForScreen(QStringLiteral("S2"), 1);
    engine->windowOpened(QStringLiteral("app|a"), QStringLiteral("S1"), 0, 0);
    QCoreApplication::processEvents();

    // Away to desktop 2, which has a window of its OWN. That matters: an
    // empty destination strip takes applyLayout's empty-resolve bail, which
    // clears the view baseline as a side effect and would leave something
    // changed on the way back, masking whether the force did any work. With
    // desktop 2 populated the return leg is a genuine no-rect-moved case.
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 2);
    engine->setActiveScreens({QStringLiteral("S1"), QStringLiteral("S2")});
    engine->windowOpened(QStringLiteral("app|b"), QStringLiteral("S1"), 0, 0);
    QCoreApplication::processEvents();

    QSignalSpy ctxSpy(engine, &ScrollEngine::stripContextChanged);
    QSignalSpy tiledSpy(engine, &ScrollEngine::windowsTiled);

    // The return, as a set CHANGE: S1 goes back to desktop 1 and stays
    // scrolling while S2 drops out of the set in the same push. That
    // combination routes through the changed-set branch rather than the
    // identical-set one, and S1 is a stayer rather than an addition.
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 1);
    engine->setActiveScreens({QStringLiteral("S1")});
    QCoreApplication::processEvents();

    bool announcedS1 = false;
    for (int i = 0; i < ctxSpy.count(); ++i) {
        if (ctxSpy.at(i).at(0).toString() == QStringLiteral("S1")) {
            announcedS1 = true;
        }
    }
    QVERIFY2(announcedS1, "a screen that stays scrolling across a set-changing switch must be announced");

    // And the batch must actually be emitted. app|a is back on the strip it
    // was last laid out on, so every rect the retile resolves equals the
    // baseline and the emit-on-change gate suppresses the batch unless the
    // switch armed the force. Without the arm the compositor is never told the
    // strip came back, and goes on painting desktop 2's state.
    // Content-checked, not just counted: S2 dropping out of the set in this
    // same push can itself produce an emission, so a bare count would pass
    // without S1's strip ever being re-asserted.
    bool sawStayingScreenWindow = false;
    for (const auto& emission : std::as_const(tiledSpy)) {
        const QJsonArray batch = QJsonDocument::fromJson(emission.at(0).toString().toUtf8()).array();
        for (const QJsonValue& v : batch) {
            if (v.toObject().value(QLatin1String("windowId")).toString() == QStringLiteral("app|a")) {
                sawStayingScreenWindow = true;
            }
        }
    }
    QVERIFY2(sawStayingScreenWindow,
             "the staying screen's switch must force a batch naming its strip even though no rect moved");
}
void TestScrollEngineStripContext::stripContextIsReAnnouncedAfterAScreenLeavesTheSet()
{
    // A screen leaving the scrolling set drops its announced epoch, so
    // re-entering announces again rather than being suppressed by an epoch it
    // was told about under a previous stint. That drop had no coverage at all:
    // deleting it broke nothing, while it is what a mode round trip depends on.
    //
    // The re-announced epoch is the SAME value, because identity tracks the
    // context and the context did not move. What changed is that the engine
    // forgot it had said so.
    QObject owner;
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    ScrollEngine* engine = makeProviderEngine(&owner, {QStringLiteral("S1")}, geometry, geometry);
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 1);
    engine->windowOpened(QStringLiteral("app|a"), QStringLiteral("S1"), 0, 0);
    QCoreApplication::processEvents();

    QSignalSpy ctxSpy(engine, &ScrollEngine::stripContextChanged);
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 2);
    engine->setActiveScreens({QStringLiteral("S1")});
    QCoreApplication::processEvents();
    QCOMPARE(ctxSpy.count(), 1);
    const QString epoch = ctxSpy.at(0).at(1).toString();

    // Out of the set (the screen's desktop flipped to another mode), then back
    // on the same context.
    engine->setActiveScreens({});
    engine->setActiveScreens({QStringLiteral("S1")});
    QCoreApplication::processEvents();

    QCOMPARE(ctxSpy.count(), 2);
    QCOMPARE(ctxSpy.at(1).at(0).toString(), QStringLiteral("S1"));
    QCOMPARE(ctxSpy.at(1).at(1).toString(), epoch);
}
void TestScrollEngineStripContext::stripContextRePushAnnouncesNothing()
{
    // The negative control: a re-push with the context unmoved announces
    // NOTHING, which is what the assertion below pins.
    //
    // That is the observable form of epoch stability. An epoch that changed on
    // every push would announce every time, making the consumer retire its
    // strip state constantly — throwing away exactly the parked-column
    // relocations the identity exists to protect, and turning a correctness fix
    // into a permanent visual regression. Identity must track the CONTEXT, not
    // the number of times it was asked. The sibling above is where a
    // re-announcement's epoch VALUE is compared.
    QObject owner;
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    ScrollEngine* engine = makeProviderEngine(&owner, {QStringLiteral("S1")}, geometry, geometry);
    engine->setCurrentDesktopForScreen(QStringLiteral("S1"), 1);
    engine->windowOpened(QStringLiteral("app|a"), QStringLiteral("S1"), 0, 0);
    QCoreApplication::processEvents();

    QSignalSpy ctxSpy(engine, &ScrollEngine::stripContextChanged);
    engine->setActiveScreens({QStringLiteral("S1")});
    engine->setActiveScreens({QStringLiteral("S1")});
    QCoreApplication::processEvents();
    QCOMPARE(ctxSpy.count(), 0);
}

void TestScrollEngineStripContext::unpinMigratesOntoTheDesktopBeingEnteredNotTheOneBeingLeft()
{
    // The unpin migration resolves its destination through currentKeyForScreen,
    // so WHEN it runs relative to the desktop switch decides which strip it
    // lands on. Released AFTER the switch it targets the desktop being
    // ENTERED — which is the desktop the pin was already holding, so the key
    // does not move and nothing migrates at all. Released before, the tracker
    // has not been updated yet, currentKeyForScreen still answers with the
    // OUTGOING desktop, and the migration drops the pinned strip on top of
    // that desktop's live one: every window it held is force-released, the
    // two desktops' strips are transposed, and nothing short of restarting
    // the daemon puts them back.
    //
    // Ordered as the real sequence runs. The pin is taken on the way OUT of
    // the sticky desktop and released on the way BACK IN to it, which is what
    // makes the stale key point at the desktop holding the real work.
    QObject owner;
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    ScrollEngine* engine = makeProviderEngine(&owner, {QStringLiteral("S1")}, geometry, geometry);
    const QString kS1 = QStringLiteral("S1");
    const auto allSticky = [](const QString&) {
        return true;
    };
    const auto noneSticky = [](const QString&) {
        return false;
    };

    // Desktop 2 holds a lone sticky window, and it is the ONLY desktop with a
    // strip — screenHasStateOnOtherDesktop would otherwise refuse the pin, so
    // this is the shape in which a pin can legitimately exist at all.
    engine->setCurrentDesktopForScreen(kS1, 2);
    engine->windowOpened(QStringLiteral("app|sticky"), kS1, 0, 0);
    QCoreApplication::processEvents();

    // Leaving desktop 2 for desktop 1 pins the screen to 2: its whole managed
    // set is sticky. One window is enough for that to hold vacuously. Still
    // all sticky at Release, so the pin survives the switch — which is what
    // makes it still be there on the way back.
    engine->updateStickyScreenPins(allSticky, PhosphorEngine::StickyPinPhase::Acquire);
    engine->setCurrentDesktopForScreen(kS1, 1);
    engine->updateStickyScreenPins(allSticky, PhosphorEngine::StickyPinPhase::Release);
    QCOMPARE(engine->stickyPinnedDesktopForScreen(kS1), 2);

    // Back to desktop 2, and the window is no longer sticky: the bracket the
    // daemon runs around every per-output desktop change.
    QSignalSpy releaseSpy(engine, &ScrollEngine::windowsReleased);
    // Acquire runs BEFORE the context moves and must not take the release arm.
    // The destination it would resolve here is desktop 1 — the one being left,
    // and the one holding the real strip.
    engine->updateStickyScreenPins(noneSticky, PhosphorEngine::StickyPinPhase::Acquire);
    QCOMPARE(engine->stickyPinnedDesktopForScreen(kS1), 2);
    QCOMPARE(releaseSpy.count(), 0);

    // Context moves, THEN release. Swapping these two lines is the old order,
    // and it fails this test with the release below — verified by mutation,
    // reproducing the field log line for line ("releasing 2 window(s) held by
    // the state the unpin migration displaced", "Migrated screen strip from
    // desktop 2 to 1").
    engine->setCurrentDesktopForScreen(kS1, 2);
    engine->updateStickyScreenPins(noneSticky, PhosphorEngine::StickyPinPhase::Release);
    QCoreApplication::processEvents();

    // The pin was held on desktop 2 and desktop 2 is where we arrived, so the
    // key did not move and no migration ran at all. THIS is what the ordering
    // buys: released early the destination resolves to desktop 1, the strip is
    // re-keyed there, and returning to desktop 2 finds nothing — the two
    // desktops transposed. The window staying keyed to desktop 2 is the
    // assertion the old order fails, and it fails it whether or not the
    // destination held windows to clobber.
    QCOMPARE(releaseSpy.count(), 0);
    QVERIFY(engine->isWindowTracked(QStringLiteral("app|sticky")));
    const auto held = engine->heldKeyForWindow(QStringLiteral("app|sticky"));
    QVERIFY(held.has_value());
    QCOMPARE(held->desktop, 2);
    QCOMPARE(held->screenId, kS1);
}

// A window on all desktops is alone on the screen, so desktop 1 holds the strip of each desktop. A window that opens
// on desktop 2 then has its column there after the next switch.
void TestScrollEngineStripContext::pinThatEnds_givesAWindowItsDesktop_data()
{
    QTest::addColumn<int>("shown"); // after desktop 2
    QTest::addColumn<QSet<int>>("desktops"); // of the second window
    QTest::addColumn<bool>("isFloat");
    QTest::addColumn<bool>("isScrolling"); // the desktop that shows then
    QTest::newRow("back to the first desktop") << 1 << QSet<int>{2} << false << true;
    QTest::newRow("to a third desktop") << 3 << QSet<int>{2} << false << true;
    QTest::newRow("a window that the user floats") << 1 << QSet<int>{2} << true << true;
    QTest::newRow("a window on both desktops") << 1 << QSet<int>{1, 2} << false << true;
    QTest::newRow("to a third desktop without a strip") << 3 << QSet<int>{2} << false << false;
    QTest::newRow("back to the first desktop without a strip") << 1 << QSet<int>{2} << false << false;
}

void TestScrollEngineStripContext::pinThatEnds_givesAWindowItsDesktop()
{
    QFETCH(int, shown);
    QFETCH(QSet<int>, desktops);
    QFETCH(bool, isFloat);
    QFETCH(bool, isScrolling);
    PinnedScreen world;
    ScrollEngine* const engine = world.engine;
    const QString& s1 = world.screen;
    const QString& both = world.both;
    const QString& second = world.second;
    world.openSecond(desktops);
    if (isFloat) {
        engine->setWindowFloat(second, true);
    }
    QCoreApplication::processEvents();
    const QVector<ScrollStripPlacedTile> before = engine->stripTilesForDesktop(s1, 2);
    QCOMPARE(before.size(), isFloat ? 1 : 2);
    const QRect stickyRect = engine->lastManagedRect(both);
    const QRect secondRect = engine->lastManagedRect(second);
    QVERIFY(stickyRect.isValid());

    QSignalSpy placement(engine, &ScrollEngine::placementChanged);
    QSignalSpy released(engine, &ScrollEngine::windowsReleased);
    world.switchTo(shown, isScrolling);
    QCOMPARE(engine->stickyPinnedDesktopForScreen(s1), 0);
    QVERIFY(placement.count() > 0);
    const PhosphorEngine::IPlacementState* const own = engine->stateForContext(s1, 2, {});
    QVERIFY(own);
    QVERIFY(own->containsWindow(both) && own->containsWindow(second));
    QCOMPARE(own->isFloating(second), isFloat);
    // The desktop out of view keeps its strip, with its own axis.
    QCOMPARE(engine->stripTilesForDesktop(s1, 2), before);
    if (!isScrolling) {
        // The window does not go to the mode of a desktop where it is not.
        QCOMPARE(released.count(), 1);
        QCOMPARE(released.at(0).at(0).toStringList(), QStringList{both});
        return;
    }
    QCOMPARE(released.count(), 0);
    const PhosphorEngine::IPlacementState* const inView = engine->stateForContext(s1, shown, {});
    QVERIFY(inView && inView->containsWindow(both));
    QCOMPARE(inView->containsWindow(second), desktops.contains(shown));

    // At the next switch, the engine knows where the windows were, so that none of them arrives.
    engine->setCurrentDesktopForScreen(s1, 2);
    QCOMPARE(engine->lastManagedRect(both), stickyRect);
    if (!isFloat) {
        QCOMPARE(engine->lastManagedRect(second), secondRect);
    }
    engine->setCurrentDesktopForScreen(s1, shown);
    world.switchTo(2);
    QCOMPARE(engine->stripTilesForDesktop(s1, 2), before);
}

// The setting keeps a window on all desktops out of the strips. A visit to desktop 2 does not take it along, so the
// copy does not either.
void TestScrollEngineStripContext::pinThatEnds_copiesNoStickyWindowThatTheSettingKeepsOut()
{
    PinnedScreen world(QString(), PhosphorEngine::StickyWindowHandling::IgnoreAll);
    QVERIFY(world.engine->isWindowFloatingInScroll(world.both));
    world.openSecond({2});
    world.switchTo(1);
    QCOMPARE(world.engine->stickyPinnedDesktopForScreen(world.screen), 0);
    const PhosphorEngine::IPlacementState* const own = world.engine->stateForContext(world.screen, 2, {});
    QVERIFY(own && own->containsWindow(world.second));
    QVERIFY(!own->containsWindow(world.both));
    const PhosphorEngine::IPlacementState* const inView = world.engine->stateForContext(world.screen, 1, {});
    QVERIFY(inView && inView->isFloating(world.both));
}

// The window went to desktop 2 of another activity, so desktop 2 of this one has nothing to get.
void TestScrollEngineStripContext::pinThatEnds_leavesOtherActivitiesAlone()
{
    const QString activity = QStringLiteral("work");
    PinnedScreen world(activity);
    world.openSecond({2});
    world.report(world.second, {2}, QStringLiteral("home"));
    QSignalSpy copied(world.engine, &ScrollEngine::pinnedStateCopied);
    world.switchTo(1);
    QCOMPARE(world.engine->stickyPinnedDesktopForScreen(world.screen), 0);
    QCOMPARE(copied.count(), 0);
    const PhosphorEngine::IPlacementState* const other = world.engine->stateForContext(world.screen, 2, activity);
    QVERIFY(!other || !other->containsWindow(world.both));
}

// A rule lets desktop 2 scroll from two windows on. The copy has them.
void TestScrollEngineStripContext::pinThatEnds_countsTheWindowsOfTheCopy_data()
{
    QTest::addColumn<int>("least");
    QTest::newRow("enough windows") << 2;
    QTest::newRow("too few windows") << 3;
}

void TestScrollEngineStripContext::pinThatEnds_countsTheWindowsOfTheCopy()
{
    QFETCH(int, least);
    PinnedScreen world;
    world.openSecond({2});
    const auto tiles = [&world] {
        const PhosphorEngine::IPlacementState* const own = world.engine->stateForContext(world.screen, 2, {});
        return own ? own->tiledWindowCount() : 0;
    };
    world.engine->setScrollingModeResolver([&tiles, least](const QString&, int desktop, const QString&) {
        return desktop != 2 || tiles() >= least;
    });
    world.switchTo(1);
    QCOMPARE(world.engine->stickyPinnedDesktopForScreen(world.screen), 0);
    QCOMPARE(tiles(), least == 2 ? 2 : 0);
}

// Desktop 2 stopped to scroll once, and its old columns wait for their windows. The copy brings these windows. A
// window that then comes back from its own workspace gets its place before the switch.
void TestScrollEngineStripContext::pinThatEnds_leavesNoOldColumnsThatWait()
{
    PinnedScreen world;
    const QString third = QStringLiteral("app|third");
    world.openSecond({2});
    world.switchTo(1);
    world.switchTo(2);
    QCOMPARE(world.engine->stickyPinnedDesktopForScreen(world.screen), 0);
    world.engine->setActiveScreens({});
    world.switchTo(1);
    world.engine->windowOpened(world.both, world.screen, 0, 0);
    QCoreApplication::processEvents();
    world.switchTo(2);
    world.openSecond({2});
    world.switchTo(1);

    world.switchTo(2);
    world.report(third, {2});
    world.engine->windowOpened(third, world.screen, 0, 0);
    QCoreApplication::processEvents();
    world.engine->holdForOwnWorkspace(third);
    world.engine->handoffRelease(third);
    world.report(third, {3});
    world.switchTo(3);
    world.engine->windowOpened(third, world.screen, 0, 0);
    QCoreApplication::processEvents();
    world.engine->returnFromOwnWorkspace(third);
    QSignalSpy hidden(world.engine, &ScrollEngine::hiddenWindowsTiled);
    world.engine->prepareReveal(world.screen, 2);
    QCOMPARE(hidden.count(), 1);
    QVERIFY(hidden.first().first().toString().contains(third));
}

void TestScrollEngineStripContext::allStickyScreenIsNotPinnedWhenAnotherDesktopHasAStrip()
{
    // The pin overrides the per-output desktop in currentKeyForScreen, so
    // while it is held every OTHER desktop's strip on that screen is
    // unreachable. That is only ever right for a screen with no desktop
    // dimension at all ("virtualdesktopsonlyonprimary", where KWin reports
    // every window on such an output as on-all-desktops). A screen the user
    // merely happens to be viewing with one sticky window on it is not that,
    // and pinning it strands the strips on its other desktops — which is how
    // one vacuously all-sticky strip came to displace five real windows.
    QObject owner;
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    ScrollEngine* engine = makeProviderEngine(&owner, {QStringLiteral("S1")}, geometry, geometry);
    const QString kS1 = QStringLiteral("S1");

    // Desktop 1 holds the real work.
    engine->setCurrentDesktopForScreen(kS1, 1);
    engine->windowOpened(QStringLiteral("app|keep1"), kS1, 0, 0);
    QCoreApplication::processEvents();

    // Desktop 2 holds one sticky window, so its managed set is vacuously
    // all-sticky.
    engine->setCurrentDesktopForScreen(kS1, 2);
    engine->windowOpened(QStringLiteral("app|sticky"), kS1, 0, 0);
    QCoreApplication::processEvents();

    engine->updateStickyScreenPins(
        [](const QString&) {
            return true;
        },
        PhosphorEngine::StickyPinPhase::Acquire);

    // No pin, so desktop 1's strip stays reachable.
    QCOMPARE(engine->stickyPinnedDesktopForScreen(kS1), 0);
    engine->setCurrentDesktopForScreen(kS1, 1);
    QCoreApplication::processEvents();
    const auto held = engine->heldKeyForWindow(QStringLiteral("app|keep1"));
    QVERIFY(held.has_value());
    QCOMPARE(held->desktop, 1);
}

void TestScrollEngineStripContext::aStickyWindowGetsAColumnOnEveryDesktopItSpans()
{
    // The defect this whole change exists for: a window on ALL desktops was
    // adopted into exactly one of them — whichever was current when it opened
    // — so on every other desktop it was visible but absent from the strip,
    // floating over the columns instead of being one. It must instead hold a
    // place in each desktop's strip, which is what lets it be sized and
    // positioned independently per desktop.
    QObject owner;
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    ScrollEngine* engine = makeProviderEngine(&owner, {QStringLiteral("S1")}, geometry, geometry);
    const QString kS1 = QStringLiteral("S1");
    const QString kSticky = QStringLiteral("app|sticky");
    // The sticky window is on every desktop; everything else is on desktop 1.
    const PhosphorEngine::DesktopSpanQuery stickyEverywhere = [&](const QString& windowId) {
        PhosphorEngine::DesktopSpan span;
        span.known = true;
        span.sticky = (windowId == kSticky);
        if (!span.sticky) {
            span.desktops = {1};
        }
        return span;
    };

    engine->setCurrentDesktopForScreen(kS1, 1);
    engine->windowOpened(QStringLiteral("app|d1"), kS1, 0, 0);
    engine->windowOpened(kSticky, kS1, 0, 0);
    QCoreApplication::processEvents();
    QVERIFY(holdsPlaceOn(engine, kS1, 1, kSticky));

    // Desktop 2: the sticky window has never been here, and before this
    // change nothing would ever put it here.
    engine->setCurrentDesktopForScreen(kS1, 2);
    engine->reconcileDesktopMemberships(kS1, stickyEverywhere);
    QCoreApplication::processEvents();
    QVERIFY(holdsPlaceOn(engine, kS1, 2, kSticky));
    // And it did NOT leave desktop 1 to get here — that is the difference
    // between belonging to both and merely following the user.
    QVERIFY(holdsPlaceOn(engine, kS1, 1, kSticky));
    // The desktop-1 window stayed where it was: adoption adds, it does not
    // drag the rest of the strip along.
    QVERIFY(holdsPlaceOn(engine, kS1, 1, QStringLiteral("app|d1")));
    QVERIFY(!holdsPlaceOn(engine, kS1, 2, QStringLiteral("app|d1")));
}

void TestScrollEngineStripContext::aSpanWindowJoinsOnlyTheDesktopsItCovers()
{
    // Sticky is the extreme case of a desktop SPAN, not its own concept: KWin
    // lets a window sit on {1,2} without being on all, and that window had the
    // identical defect. Driving membership off the span covers both, and the
    // span shrinking has to take the membership back again.
    QObject owner;
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    ScrollEngine* engine = makeProviderEngine(&owner, {QStringLiteral("S1")}, geometry, geometry);
    const QString kS1 = QStringLiteral("S1");
    const QString kSpan = QStringLiteral("app|span");
    QSet<int> span{1, 2};
    const PhosphorEngine::DesktopSpanQuery spanOf = [&](const QString& windowId) {
        PhosphorEngine::DesktopSpan result;
        result.known = true;
        result.desktops = (windowId == kSpan) ? span : QSet<int>{1};
        return result;
    };

    engine->setCurrentDesktopForScreen(kS1, 1);
    engine->windowOpened(kSpan, kS1, 0, 0);
    QCoreApplication::processEvents();

    // Desktop 2 is in the span, so it joins.
    engine->setCurrentDesktopForScreen(kS1, 2);
    engine->reconcileDesktopMemberships(kS1, spanOf);
    QCoreApplication::processEvents();
    QVERIFY(holdsPlaceOn(engine, kS1, 2, kSpan));

    // Desktop 3 is not, so it does not.
    engine->setCurrentDesktopForScreen(kS1, 3);
    engine->reconcileDesktopMemberships(kS1, spanOf);
    QCoreApplication::processEvents();
    QVERIFY(!holdsPlaceOn(engine, kS1, 3, kSpan));

    // The span shrinks to desktop 1 alone (the window was un-stuck from 2).
    // The place it held on desktop 2 has to go back, or it stays a column on
    // a desktop it no longer occupies.
    span = QSet<int>{1};
    engine->setCurrentDesktopForScreen(kS1, 2);
    engine->reconcileDesktopMemberships(kS1, spanOf);
    QCoreApplication::processEvents();
    QVERIFY(!holdsPlaceOn(engine, kS1, 2, kSpan));
    QVERIFY(holdsPlaceOn(engine, kS1, 1, kSpan));
}

// The engine commits a column that the viewport does not show below all
// outputs. A picture of the whole desktop needs its place on the strip, also
// while another desktop is in view.
void TestScrollEngineStripContext::theTilesOfAStripHaveTheirOwnPlaces()
{
    QObject owner;
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    const QString s1 = QStringLiteral("S1");
    ScrollEngine* engine = makeProviderEngine(&owner, {s1}, geometry, geometry);
    QCOMPARE(engine->stripTilesForDesktop(s1, 1), QVector<ScrollStripPlacedTile>());
    engine->setCurrentDesktopForScreen(s1, 1);
    const QStringList ids{QStringLiteral("app|a"), QStringLiteral("app|b"), QStringLiteral("app|c"),
                          QStringLiteral("app|d"), QStringLiteral("app|e")};
    for (const QString& id : ids) {
        engine->windowOpened(id, s1, 0, 0);
    }
    QCoreApplication::processEvents();

    const QVector<ScrollStripPlacedTile> shown = engine->stripTilesForDesktop(s1, 1);
    QCOMPARE(shown, engine->stripTilesForDesktop(s1, 0));
    QCOMPARE(shown.size(), ids.size());
    const StripAxis axis = ScrollTestUtils::Ax::vertical() ? StripAxis::vertical() : StripAxis::horizontal();
    int parked = 0;
    for (qsizetype i = 0; i < shown.size(); ++i) {
        QCOMPARE(shown.at(i).windowId, ids.at(i));
        QVERIFY(!shown.at(i).hidden);
        // One after the other, with the same place across the strip.
        QCOMPARE(axis.crossLow(shown.at(i).rect), axis.crossLow(shown.first().rect));
        QVERIFY(i == 0 || axis.mainLow(shown.at(i).rect) > axis.mainHigh(shown.at(i - 1).rect));
        const QRect committed = engine->lastManagedRect(ids.at(i));
        if (shown.at(i).rect.intersects(defaultScreenRect())) {
            QCOMPARE(committed, shown.at(i).rect);
        } else {
            ++parked;
            QVERIFY(committed.top() > defaultScreenRect().bottom());
            QCOMPARE(committed.size(), shown.at(i).rect.size());
        }
    }
    QVERIFY2(parked > 0, "no column is outside the screen");

    // The strip keeps these places while another desktop is in view.
    engine->setCurrentDesktopForScreen(s1, 2);
    engine->windowOpened(QStringLiteral("app|other"), s1, 0, 0);
    QCoreApplication::processEvents();
    QCOMPARE(engine->stripTilesForDesktop(s1, 1), shown);
    QCOMPARE(engine->stripTilesForDesktop(s1, 0).size(), 1);
    QCOMPARE(engine->stripTilesForDesktop(s1, 2), engine->stripTilesForDesktop(s1, 0));
    QCOMPARE(engine->stripTilesForDesktop(s1, 3), QVector<ScrollStripPlacedTile>());
}

void TestScrollEngineStripContext::theTilesOfAHiddenStripAreThoseOfTheSwitch_data()
{
    QTest::addColumn<QVariantMap>("overrides"); // of the desktop in view
    QTest::addColumn<bool>("isKnown"); // the hidden desktop was in view with no overrides
    const QVariantMap centered{
        {ScrollPerScreenKeys::centerFocusedColumn(), static_cast<int>(CenterFocusedColumn::Always)}};
    // 1 is horizontal and 2 is vertical.
    const QVariantMap otherAxis{{ScrollPerScreenKeys::stripAxis(), ScrollTestUtils::Ax::vertical() ? 1 : 2}};
    QTest::newRow("smaller work area") << QVariantMap{} << false;
    QTest::newRow("centered") << centered << false;
    QTest::newRow("other axis") << otherAxis << false;
    QTest::newRow("centered, not on the hidden desktop") << centered << true;
    QTest::newRow("other axis, not on the hidden desktop") << otherAxis << true;
}

// The work area and the settings of the screen change while the desktop is
// hidden. A desktop with no settings yet gets those of the desktop in view, and
// one that the screen showed with none keeps none.
void TestScrollEngineStripContext::theTilesOfAHiddenStripAreThoseOfTheSwitch()
{
    QFETCH(const QVariantMap, overrides);
    QFETCH(const bool, isKnown);
    QObject owner;
    QRect area = defaultScreenRect();
    const GeometryFn geometry = [&area](const QString&) {
        return area;
    };
    const QString s1 = QStringLiteral("S1");
    ScrollEngine* engine = makeProviderEngine(&owner, {s1}, geometry, geometry);
    engine->setCurrentDesktopForScreen(s1, 1);
    for (const QString& id : {QStringLiteral("app|a"), QStringLiteral("app|b"), QStringLiteral("app|c"),
                              QStringLiteral("app|d"), QStringLiteral("app|e")}) {
        engine->windowOpened(id, s1, 0, 0);
    }
    engine->windowFocused(QStringLiteral("app|c"), s1);
    if (isKnown) {
        engine->applyPerScreenConfig(s1, {});
    }
    QCoreApplication::processEvents();
    const QVector<ScrollStripPlacedTile> before = engine->stripTilesForDesktop(s1, 1);

    engine->setCurrentDesktopForScreen(s1, 2);
    area.setSize(area.size() * 0.8);
    engine->applyPerScreenConfig(s1, overrides);
    QCoreApplication::processEvents();
    const QVector<ScrollStripPlacedTile> hidden = engine->stripTilesForDesktop(s1, 1);
    QCOMPARE(hidden.size(), before.size());
    QVERIFY(hidden != before);

    // The steps of a host at a switch.
    engine->setCurrentDesktopForScreen(s1, 1);
    engine->setActiveScreens({s1});
    engine->applyPerScreenConfig(s1, isKnown ? QVariantMap{} : overrides);
    QCoreApplication::processEvents();
    QCOMPARE(engine->stripTilesForDesktop(s1, 0), hidden);
    int onScreen = 0;
    for (const ScrollStripPlacedTile& tile : hidden) {
        if (area.contains(tile.rect)) {
            ++onScreen;
            QCOMPARE(engine->lastManagedRect(tile.windowId), tile.rect);
        }
    }
    QVERIFY(onScreen > 0);
}

// A host floats a minimized window only when its desktop is in view. A picture
// of the hidden desktop leaves the window out before that, with no gap.
void TestScrollEngineStripContext::theTilesOfAHiddenStripLeaveWindowsOut_data()
{
    QTest::addColumn<QStringList>("leftOut");
    QTest::addColumn<QVariantMap>("overrides"); // of the screen
    QTest::addColumn<bool>("isKnown"); // the hidden desktop was in view with the overrides
    QTest::addColumn<bool>("isPanned"); // the user moved the view of the hidden desktop
    QTest::addColumn<QList<qreal>>("widths"); // of the columns, or none for the default
    const QString a = QStringLiteral("app|a");
    const QString c = QStringLiteral("app|c");
    const QStringList others{a, QStringLiteral("app|b"), QStringLiteral("app|d"), QStringLiteral("app|e")};
    const QVariantMap centered{
        {ScrollPerScreenKeys::centerFocusedColumn(), static_cast<int>(CenterFocusedColumn::Always)}};
    const QVariantMap otherAxis{{ScrollPerScreenKeys::stripAxis(), ScrollTestUtils::Ax::vertical() ? 1 : 2}};
    const QVariantMap smartGaps{{ScrollPerScreenKeys::smartGaps(), true}};
    QTest::newRow("before the focused one") << QStringList{a} << QVariantMap{} << true << false << QList<qreal>{};
    QTest::newRow("the focused one") << QStringList{c} << QVariantMap{} << true << false << QList<qreal>{};
    QTest::newRow("two") << QStringList{a, c} << QVariantMap{} << true << false << QList<qreal>{};
    QTest::newRow("a window that the strip does not have")
        << QStringList{QStringLiteral("app|none")} << QVariantMap{} << true << false << QList<qreal>{};
    QTest::newRow("smart gaps, one stays") << others << smartGaps << true << false << QList<qreal>{};
    QTest::newRow("centered, the user moved the view") << QStringList{a} << centered << true << true << QList<qreal>{};
    QTest::newRow("other axis, the focused one") << QStringList{c} << otherAxis << false << false << QList<qreal>{};
    // After c, the wide d takes the view with it, and e stays behind.
    const QStringList focusedAndNext{c, QStringLiteral("app|d")};
    const QList<qreal> widths{0.5, 0.5, 0.3, 0.9, 0.3};
    QTest::newRow("two, the next one is wide") << focusedAndNext << QVariantMap{} << true << false << widths;
    QTest::newRow("other axis, the next one is wide") << focusedAndNext << otherAxis << false << false << widths;
    QTest::newRow("a window with a new class")
        << QStringList{QStringLiteral("other|c")} << QVariantMap{} << true << false << QList<qreal>{};
}

void TestScrollEngineStripContext::theTilesOfAHiddenStripLeaveWindowsOut()
{
    QFETCH(const QStringList, leftOut);
    QFETCH(const QVariantMap, overrides);
    QFETCH(const bool, isKnown);
    QFETCH(const bool, isPanned);
    QFETCH(const QList<qreal>, widths);
    QObject owner;
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    const QString s1 = QStringLiteral("S1");
    ScrollEngine* engine = makeProviderEngine(&owner, {s1}, geometry, geometry);
    engine->setContextGapProvider([](const QString&, int, const QString&) {
        return QVariantMap{{QStringLiteral("InnerGap"), ScrollTestUtils::kEngineInnerGap},
                           {QStringLiteral("OuterGap"), 20}};
    });
    auto* registry = new PhosphorEngine::WindowRegistry(&owner);
    engine->setWindowRegistry(registry);
    engine->setCurrentDesktopForScreen(s1, 1);
    if (isKnown) {
        engine->applyPerScreenConfig(s1, overrides);
    }
    const QStringList ids{QStringLiteral("app|a"), QStringLiteral("app|b"), QStringLiteral("app|c"),
                          QStringLiteral("app|d"), QStringLiteral("app|e")};
    for (const QString& id : ids) {
        registry->canonicalizeWindowId(id); // a host does this for each new window
        engine->windowOpened(id, s1, 0, 0);
    }
    for (qsizetype i = 0; i < widths.size(); ++i) {
        engine->windowFocused(ids[i], s1);
        engine->setColumnWidth(ColumnWidth::makeProportion(widths[i]), s1);
    }
    engine->windowFocused(ids.first(), s1); // c is then at the end of the view
    engine->windowFocused(QStringLiteral("app|c"), s1);
    QCoreApplication::processEvents();
    if (isPanned) {
        const auto centeredTiles = engine->stripTilesForDesktop(s1, 1);
        engine->commitScrollPan(500, 0, s1);
        QCoreApplication::processEvents();
        QVERIFY(engine->stripTilesForDesktop(s1, 1) != centeredTiles);
    }
    const QVector<ScrollStripPlacedTile> before = engine->stripTilesForDesktop(s1, 1);
    QCOMPARE(engine->stripTilesForDesktop(s1, 1, leftOut), before); // the desktop in view

    engine->setCurrentDesktopForScreen(s1, 2);
    engine->applyPerScreenConfig(s1, overrides);
    QCoreApplication::processEvents();
    const QVector<ScrollStripPlacedTile> hidden = engine->stripTilesForDesktop(s1, 1, leftOut);
    if (isKnown) {
        QCOMPARE(engine->stripTilesForDesktop(s1, 1), before);
    }
    for (const ScrollStripPlacedTile& tile : hidden) {
        QVERIFY(!std::ranges::contains(leftOut, tile.windowId, [&](const QString& id) {
            return registry->canonicalizeForLookup(id);
        }));
    }

    // The steps of a host at a switch.
    engine->setCurrentDesktopForScreen(s1, 1);
    engine->setActiveScreens({s1});
    engine->applyPerScreenConfig(s1, overrides);
    for (const QString& id : leftOut) {
        engine->setWindowFloat(id, true);
    }
    QCoreApplication::processEvents();
    QCOMPARE(engine->stripTilesForDesktop(s1, 0), hidden);
}

QTEST_GUILESS_MAIN(TestScrollEngineStripContext)

void TestScrollEngineStripContext::announcedStripEpochsMatchTheAnnouncements()
{
    // The bring-up seed. A consumer that connects after a screen was announced
    // reads the epoch here, so the reader must answer exactly what the signal
    // carried. Otherwise the first comparison after a late connect retires
    // state on a strip that did not change, or keeps state on one that did.
    QObject owner;
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    ScrollEngine* engine = makeProviderEngine(&owner, {QStringLiteral("S1")}, geometry, geometry);
    const QString kS1 = QStringLiteral("S1");
    engine->setCurrentDesktopForScreen(kS1, 1);
    engine->windowOpened(QStringLiteral("app|a"), kS1, 0, 0);
    QCoreApplication::processEvents();

    QSignalSpy ctxSpy(engine, &ScrollEngine::stripContextChanged);
    engine->setCurrentDesktopForScreen(kS1, 2);
    engine->setActiveScreens({kS1});
    QCoreApplication::processEvents();
    QCOMPARE(ctxSpy.count(), 1);
    QCOMPARE(engine->announcedStripEpochs().value(kS1), ctxSpy.at(0).at(1).toString());

    engine->setCurrentDesktopForScreen(kS1, 1);
    engine->setActiveScreens({kS1});
    QCoreApplication::processEvents();
    QCOMPARE(ctxSpy.count(), 2);
    QCOMPARE(engine->announcedStripEpochs().value(kS1), ctxSpy.at(1).at(1).toString());

    // A screen that leaves the set has no epoch to seed: its next
    // announcement is a first one, and a seeded stale value would make that
    // announcement compare against a strip the consumer already retired.
    engine->setActiveScreens({});
    QCoreApplication::processEvents();
    QVERIFY(!engine->announcedStripEpochs().contains(kS1));
}

void TestScrollEngineStripContext::aStickyWindowKeepsTheAppliedRectOfEachDesktop()
{
    // The applied-rect baseline is keyed by window id, and applyLayout reads
    // park and arrive from it. A sticky window has a column on each desktop,
    // with a different rect in each. With one baseline for both, a switch
    // back compared this desktop's relayout against the rect the OTHER
    // desktop applied. The engine keeps one copy for each context and swaps
    // them when the screen's context moves.
    QObject owner;
    const GeometryFn geometry = [](const QString&) {
        return defaultScreenRect();
    };
    ScrollEngine* engine = makeProviderEngine(&owner, {QStringLiteral("S1")}, geometry, geometry);
    const QString kS1 = QStringLiteral("S1");
    const QString kSticky = QStringLiteral("app|sticky");
    const PhosphorEngine::DesktopSpanQuery stickyEverywhere = [&](const QString& windowId) {
        PhosphorEngine::DesktopSpan span;
        span.known = true;
        span.sticky = (windowId == kSticky);
        if (!span.sticky) {
            span.desktops = {1};
        }
        return span;
    };

    // Desktop 1 holds a column before the sticky one, desktop 2 holds the
    // sticky window alone, so the window has a different rect on each.
    engine->setCurrentDesktopForScreen(kS1, 1);
    engine->windowOpened(QStringLiteral("app|d1"), kS1, 0, 0);
    engine->windowOpened(kSticky, kS1, 0, 0);
    QCoreApplication::processEvents();
    const QRect onDesktop1 = engine->lastManagedRect(kSticky);
    QVERIFY(onDesktop1.isValid());

    engine->setCurrentDesktopForScreen(kS1, 2);
    engine->reconcileDesktopMemberships(kS1, stickyEverywhere);
    engine->setActiveScreens({kS1});
    QCoreApplication::processEvents();
    const QRect onDesktop2 = engine->lastManagedRect(kSticky);
    QVERIFY(onDesktop2.isValid());
    QVERIFY2(onDesktop1 != onDesktop2, "the fixture must give the sticky window a different rect on each desktop");

    // The context moves before any relayout, which is the moment applyLayout
    // reads the baseline. It must already be desktop 1's rect.
    engine->setCurrentDesktopForScreen(kS1, 1);
    QCOMPARE(engine->lastManagedRect(kSticky), onDesktop1);
    engine->setCurrentDesktopForScreen(kS1, 2);
    QCOMPARE(engine->lastManagedRect(kSticky), onDesktop2);
}

#include "test_scrollengine_stripcontext.moc"
