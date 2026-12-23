// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/InteractiveResize.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorScrollEngine/ScrollState.h>

#include "scrollstriptestutils.h"
#include "scrollstubsettings.h"

#include <QSignalSpy>
#include <QtTest>

#include <memory>

using namespace PhosphorEngine;
using namespace PhosphorScrollEngine;

namespace Ax = ScrollTestUtils::Ax;
using ScrollTestUtils::makeProviderEngine;

namespace {

ResizeEdge mainHighEdge()
{
    return Ax::vertical() ? ResizeEdge::Bottom : ResizeEdge::Right;
}

ResizeEdge crossLowEdge()
{
    return Ax::vertical() ? ResizeEdge::Left : ResizeEdge::Top;
}

ResizeEdge crossHighEdge()
{
    return Ax::vertical() ? ResizeEdge::Right : ResizeEdge::Bottom;
}

QPoint roleDelta(int mainDelta, int crossDelta)
{
    return Ax::vertical() ? QPoint(crossDelta, mainDelta) : QPoint(mainDelta, crossDelta);
}

} // namespace

class TestScrollEngineInteractiveResize : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        AX_GUARD_SUITE();
    }

    void floatingAndScreenBoundaryRejected()
    {
        std::unique_ptr<ScrollEngine> engine(makeProviderEngine(nullptr, {QStringLiteral("S1")}));
        engine->windowOpened(QStringLiteral("w1"), QStringLiteral("S1"));
        engine->windowOpened(QStringLiteral("w2"), QStringLiteral("S1"));
        engine->setWindowFloat(QStringLiteral("w2"), true, QStringLiteral("S1"));

        // Floating window cannot begin an interactive resize session.
        QVERIFY(
            !engine->beginInteractiveResize(QStringLiteral("w2"), mainHighEdge(), QStringLiteral("S1")).has_value());

        // Cross-low edge of top tile is pinned to work-area boundary.
        QVERIFY(
            !engine->beginInteractiveResize(QStringLiteral("w1"), crossLowEdge(), QStringLiteral("S1")).has_value());

        // Conflicting opposite edges on same axis rejected.
        QVERIFY(!engine
                     ->beginInteractiveResize(QStringLiteral("w1"), ResizeEdge::Left | ResizeEdge::Right,
                                              QStringLiteral("S1"))
                     .has_value());
    }

    void columnEdgeDragIncrementalMatchesSingleStepAndIsSideEffectFree()
    {
        std::unique_ptr<ScrollEngine> engine(makeProviderEngine(nullptr, {QStringLiteral("S1")}));
        const QString a = QStringLiteral("a");
        const QString b = QStringLiteral("b");
        engine->windowOpened(a, QStringLiteral("S1"));
        engine->windowOpened(b, QStringLiteral("S1"));
        engine->windowFocused(a, QStringLiteral("S1"));
        QCoreApplication::processEvents();

        auto* state = static_cast<ScrollState*>(engine->stateForScreen(QStringLiteral("S1")));
        QVERIFY(state != nullptr);
        const ScrollLayoutParams params = ScrollTestUtils::engineParams();
        const ResolvedStrip before = state->strip().relayout(params);
        QCOMPARE(before.columns.size(), 2);
        const QRect aBefore = before.columns[0].tiles[0].rect;
        const QRect bBefore = before.columns[1].tiles[0].rect;

        QSignalSpy tiledSpy(engine.get(), &ScrollEngine::windowsTiled);
        QSignalSpy changedSpy(engine.get(), &ScrollEngine::placementChanged);

        // Session 1: incremental updates ending at +150 along the main axis.
        auto h1 = engine->beginInteractiveResize(a, mainHighEdge(), QStringLiteral("S1"));
        QVERIFY(h1.has_value());
        QVERIFY(h1->isValid());

        LayoutProposal pStep;
        for (int delta : {25, 60, 110, 150}) {
            pStep = engine->updateInteractiveResize(*h1, roleDelta(delta, 0));
            QVERIFY(pStep.valid);
        }

        // No engine state mutated and no signals emitted during update.
        QCOMPARE(tiledSpy.count(), 0);
        QCOMPARE(changedSpy.count(), 0);
        QCOMPARE(state->strip().relayout(params).columns[0].tiles[0].rect, aBefore);
        QCOMPARE(state->strip().relayout(params).columns[1].tiles[0].rect, bBefore);

        // Session 2: single update with total +150 must match bit-for-bit.
        auto h2 = engine->beginInteractiveResize(a, mainHighEdge(), QStringLiteral("S1"));
        QVERIFY(h2.has_value());
        const LayoutProposal pDirect = engine->updateInteractiveResize(*h2, roleDelta(150, 0));
        QVERIFY(pDirect.valid);
        QCOMPARE(pStep.frames, pDirect.frames);

        // Column a grew by +150; column b kept its main extent and shifted by +150.
        const QRect aProp = pDirect.frameFor(a);
        const QRect bProp = pDirect.frameFor(b);
        QCOMPARE(Ax::mainLen(aProp), Ax::mainLen(aBefore) + 150);
        QCOMPARE(Ax::mainLen(bProp), Ax::mainLen(bBefore));
        QCOMPARE(Ax::mainPos(bProp), Ax::mainPos(bBefore) + 150);

        engine->cancelInteractiveResize(*h2);
        QVERIFY(engine->commitInteractiveResize(*h1));
        QCoreApplication::processEvents();

        // After commit, strip persists the new column width.
        const ResolvedStrip after = state->strip().relayout(params);
        QCOMPARE(Ax::mainLen(after.columns[0].tiles[0].rect), Ax::mainLen(aBefore) + 150);
        QCOMPARE(Ax::mainLen(after.columns[1].tiles[0].rect), Ax::mainLen(bBefore));

        // Stale handle is rejected after commit.
        QVERIFY(!engine->updateInteractiveResize(*h1, roleDelta(200, 0)).valid);
        QVERIFY(!engine->commitInteractiveResize(*h1));
    }

    void columnDragRespectsMinimumMainSize()
    {
        std::unique_ptr<ScrollEngine> engine(makeProviderEngine(nullptr, {QStringLiteral("S1")}));
        const QString a = QStringLiteral("a");
        const QString b = QStringLiteral("b");
        const QSize minA = Ax::vertical() ? QSize(200, 450) : QSize(450, 200);
        engine->windowOpened(a, QStringLiteral("S1"), minA.width(), minA.height());
        engine->windowOpened(b, QStringLiteral("S1"));
        QCoreApplication::processEvents();

        auto handle = engine->beginInteractiveResize(a, mainHighEdge(), QStringLiteral("S1"));
        QVERIFY(handle.has_value());

        // Try to shrink column a far past its 450px minimum.
        const LayoutProposal proposal = engine->updateInteractiveResize(*handle, roleDelta(-550, 0));
        QVERIFY(proposal.valid);
        QVERIFY2(Ax::mainLen(proposal.frameFor(a)) >= 450,
                 qPrintable(QStringLiteral("Expected main >= 450, got %1").arg(Ax::mainLen(proposal.frameFor(a)))));

        engine->cancelInteractiveResize(*handle);
    }

    void stackedColumnCrossDragRespectsMinimumCrossSizes()
    {
        std::unique_ptr<ScrollEngine> engine(makeProviderEngine(nullptr, {QStringLiteral("S1")}));
        const QString a = QStringLiteral("a");
        const QString b = QStringLiteral("b");
        const QSize minA = Ax::vertical() ? QSize(250, 200) : QSize(200, 250);
        const QSize minB = Ax::vertical() ? QSize(300, 200) : QSize(200, 300);
        engine->windowOpened(a, QStringLiteral("S1"), minA.width(), minA.height());
        engine->windowOpened(b, QStringLiteral("S1"), minB.width(), minB.height());
        engine->windowFocused(a, QStringLiteral("S1"));
        engine->consumeWindowIntoColumn(QStringLiteral("S1"));
        QCoreApplication::processEvents();

        auto* state = static_cast<ScrollState*>(engine->stateForScreen(QStringLiteral("S1")));
        QVERIFY(state != nullptr);
        QCOMPARE(state->strip().columns().size(), 1);
        QCOMPARE(state->strip().columns()[0].tiles.size(), 2);

        auto handle = engine->beginInteractiveResize(a, crossHighEdge(), QStringLiteral("S1"));
        QVERIFY(handle.has_value());

        // Drag far toward b: b must never shrink below 300.
        const LayoutProposal growA = engine->updateInteractiveResize(*handle, roleDelta(0, 500));
        QVERIFY(growA.valid);
        QVERIFY(Ax::crossLen(growA.frameFor(a)) >= 250);
        QVERIFY(Ax::crossLen(growA.frameFor(b)) >= 300);

        // Drag far toward a: a must never shrink below 250.
        const LayoutProposal shrinkA = engine->updateInteractiveResize(*handle, roleDelta(0, -500));
        QVERIFY(shrinkA.valid);
        QVERIFY(Ax::crossLen(shrinkA.frameFor(a)) >= 250);
        QVERIFY(Ax::crossLen(shrinkA.frameFor(b)) >= 300);

        engine->cancelInteractiveResize(*handle);
    }

    void cancelRestoresLayoutAndInvalidatesHandle()
    {
        std::unique_ptr<ScrollEngine> engine(makeProviderEngine(nullptr, {QStringLiteral("S1")}));
        const QString a = QStringLiteral("a");
        const QString b = QStringLiteral("b");
        engine->windowOpened(a, QStringLiteral("S1"));
        engine->windowOpened(b, QStringLiteral("S1"));
        engine->windowFocused(a, QStringLiteral("S1"));
        QCoreApplication::processEvents();

        auto* state = static_cast<ScrollState*>(engine->stateForScreen(QStringLiteral("S1")));
        const ScrollLayoutParams params = ScrollTestUtils::engineParams();
        const ResolvedStrip before = state->strip().relayout(params);

        auto handle = engine->beginInteractiveResize(a, mainHighEdge(), QStringLiteral("S1"));
        QVERIFY(handle.has_value());
        QVERIFY(engine->updateInteractiveResize(*handle, roleDelta(120, 0)).valid);
        engine->cancelInteractiveResize(*handle);

        const ResolvedStrip after = state->strip().relayout(params);
        QCOMPARE(after.columns[0].tiles[0].rect, before.columns[0].tiles[0].rect);
        QCOMPARE(after.columns[1].tiles[0].rect, before.columns[1].tiles[0].rect);

        // Canceled handle must be rejected.
        QVERIFY(!engine->updateInteractiveResize(*handle, roleDelta(50, 0)).valid);
        QVERIFY(!engine->commitInteractiveResize(*handle));
    }

    void cancelKeepsTheWindowsThatOpenedAndClosed()
    {
        std::unique_ptr<ScrollEngine> engine(makeProviderEngine(nullptr, {QStringLiteral("S1")}));
        const QString screen = QStringLiteral("S1");
        const QString a = QStringLiteral("a");
        const QString b = QStringLiteral("b");
        const QString c = QStringLiteral("c");
        engine->windowOpened(a, screen);
        engine->windowOpened(b, screen);
        engine->windowFocused(a, screen);
        QCoreApplication::processEvents();

        auto handle = engine->beginInteractiveResize(a, mainHighEdge(), screen);
        QVERIFY(handle.has_value());
        QVERIFY(engine->updateInteractiveResize(*handle, roleDelta(120, 0)).valid);
        engine->windowOpened(c, screen);
        engine->windowClosed(b);
        engine->cancelInteractiveResize(*handle);

        auto* state = static_cast<ScrollState*>(engine->stateForScreen(screen));
        QVERIFY(state->strip().containsWindow(a));
        QVERIFY(!state->strip().containsWindow(b));
        QVERIFY(state->strip().containsWindow(c));
    }

    void linkedGroupCenteredResizeSubSpanForEachMember()
    {
        QObject owner;
        auto* settings = new ScrollTestUtils::StubScrollSettings(&owner);
        settings->centerFocused = static_cast<int>(CenterFocusedColumn::Always);
        settings->widthKind = static_cast<int>(DefaultWidthKind::Fixed);
        settings->widthValue = 250.0;
        settings->innerGap = 10;
        ScrollEngine* engine = makeProviderEngine(&owner, {QStringLiteral("S1")});
        engine->setEngineSettings(settings);
        engine->refreshConfigFromSettings();

        const QString a = QStringLiteral("a");
        const QString b = QStringLiteral("b");
        const QString c = QStringLiteral("c");
        engine->windowOpened(a, QStringLiteral("S1"));
        engine->windowOpened(b, QStringLiteral("S1"));
        engine->windowOpened(c, QStringLiteral("S1"));
        QVERIFY(engine->linkColumnForWindow(a, 1, QStringLiteral("S1")));
        QVERIFY(engine->linkColumnForWindow(b, 1, QStringLiteral("S1")));
        QCoreApplication::processEvents();

        // Work area main extent is 1200, outer gap 0, inner gap 10.
        // Group is [a(250), b(250), c(250)].
        // Earlier/later extents for each member:
        //   a: earlier=0, later=250+10+250=510 -> low=0, extent=1200-(510+10)=680
        //   b: earlier=250, later=250 -> low=250+10=260, extent=1200-(500+20)=680
        //   c: earlier=510, later=0 -> low=510+10=520, extent=1200-(510+10)=680
        engine->windowFocused(a, QStringLiteral("S1"));
        const auto spanA = engine->centeredResizeSpan(a);
        QVERIFY(spanA.isValid());
        QCOMPARE(spanA.low, 0);
        QCOMPARE(spanA.extent, 680);

        engine->windowFocused(b, QStringLiteral("S1"));
        const auto spanB = engine->centeredResizeSpan(b);
        QVERIFY(spanB.isValid());
        QCOMPARE(spanB.low, 260);
        QCOMPARE(spanB.extent, 680);

        engine->windowFocused(c, QStringLiteral("S1"));
        const auto spanC = engine->centeredResizeSpan(c);
        QVERIFY(spanC.isValid());
        QCOMPARE(spanC.low, 520);
        QCOMPARE(spanC.extent, 680);
    }
};

QTEST_GUILESS_MAIN(TestScrollEngineInteractiveResize)
#include "test_scrollengine_interactiveresize.moc"
