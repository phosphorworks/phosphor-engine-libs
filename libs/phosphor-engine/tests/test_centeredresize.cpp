// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/CenteredResize.h>

#include <QtTest/QtTest>

using namespace PhosphorEngine::CenteredResize;

namespace {
QString describe(const std::optional<Extent>& e)
{
    return e ? QStringLiteral("low %1 size %2").arg(e->low).arg(e->size) : QStringLiteral("none");
}
} // namespace

// The span of a 1200 px work area that starts at x 0, and a 600 px window
// centered in it at 300.
class TestCenteredResize : public QObject
{
    Q_OBJECT

private:
    const Span m_span{0, 1200, false};

    // The extent for a drag that moves only the right edge by @p dx.
    std::optional<Extent> rightDrag(double dx, double minSize = 0, double maxSize = 0) const
    {
        return symmetricExtent(300, 600, 300, 600 + dx, minSize, maxSize, m_span);
    }
    // The extent for a drag that moves only the left edge by @p dx.
    std::optional<Extent> leftDrag(double dx, double minSize = 0, double maxSize = 0) const
    {
        return symmetricExtent(300, 600, 300 + dx, 600 - dx, minSize, maxSize, m_span);
    }

private Q_SLOTS:
    void aDragOfOneEdgeMovesTheOtherEdgeTheSameDistance()
    {
        // The right edge out by 100: 800 wide, both edges out by 100.
        const std::optional<Extent> grown = rightDrag(100);
        QVERIFY2(grown == (Extent{200, 800}), qPrintable(describe(grown)));
        // The left edge in by 50: 500 wide, both edges in by 50.
        const std::optional<Extent> shrunk = leftDrag(50);
        QVERIFY2(shrunk == (Extent{350, 500}), qPrintable(describe(shrunk)));
        // The left edge out by 100 gives the same as the right edge out by 100.
        QCOMPARE(leftDrag(-100), grown);
    }

    void theSizeStopsAtTheSpan()
    {
        // 600 + 2 * 400 is 1400, past the 1200 span: the window fills it.
        const std::optional<Extent> full = rightDrag(400);
        QVERIFY2(full == (Extent{0, 1200}), qPrintable(describe(full)));
        // A maximum frame size below the span is the limit.
        const std::optional<Extent> capped = rightDrag(400, 0, 900);
        QVERIFY2(capped == (Extent{150, 900}), qPrintable(describe(capped)));
    }

    void theSizeStopsAtTheMinimum()
    {
        // 600 - 2 * 200 is 200, below a 450 minimum: 450.
        const std::optional<Extent> atMin = leftDrag(200, 450);
        QVERIFY2(atMin == (Extent{375, 450}), qPrintable(describe(atMin)));
        // Past the center the size never goes below 1 pixel.
        const std::optional<Extent> tiny = rightDrag(-400);
        QVERIFY(tiny);
        QCOMPARE(tiny->size, 1);
        // A minimum larger than the span wins, as the window cannot be
        // smaller, and the window starts at the span's low edge, where the
        // engine puts a column that does not fit.
        const std::optional<Extent> wide = rightDrag(0.5, 1300);
        QVERIFY(wide);
        QCOMPARE(wide->size, 1300);
        QCOMPARE(wide->low, 0);
        // The span's own minimum (a floor of the window's group) holds the
        // size too: 600 - 2 * 200 is 200, held to 500.
        Span floored = m_span;
        floored.minSize = 500;
        const std::optional<Extent> held = symmetricExtent(300, 600, 300, 400, 0, 0, floored);
        QVERIFY2(held == (Extent{350, 500}), qPrintable(describe(held)));
    }

    void theWindowIsPlacedWhereTheEngineCentersIt()
    {
        // An odd size: the low edge is the engine's (extent - size) / 2.
        const std::optional<Extent> odd = rightDrag(50.5);
        QVERIFY(odd);
        QCOMPARE(odd->size, 701);
        QCOMPARE(odd->low, (1200 - 701) / 2);
        // A span that does not start at 0, on the vertical axis.
        const Span vertical{40, 800, true};
        const std::optional<Extent> down = symmetricExtent(240, 400, 240, 450, 0, 0, vertical);
        QVERIFY2(down == (Extent{190, 500}), qPrintable(describe(down)));
    }

    void aFractionalDragIsRoundedToWholePixels()
    {
        // KWin reports fractional edges at scale 1.25: 0.8 px of drag is 1.6
        // px of width, rounded to 2.
        const std::optional<Extent> small = rightDrag(0.8);
        QVERIFY(small);
        QCOMPARE(small->size, 602);
        QCOMPARE(small->low, 299);
    }

    void otherDragsHaveNoSymmetricExtent()
    {
        // Both edges moved: the caller keeps the stepped extent.
        QVERIFY(!symmetricExtent(300, 600, 250, 700, 0, 0, m_span));
        // Neither moved, also when the frame is fractional.
        QVERIFY(!symmetricExtent(300.4, 600, 300.4, 600, 0, 0, m_span));
        // An edge within EdgeMoveTolerance of its start has not moved.
        QVERIFY(!symmetricExtent(300.4, 600, 300.405, 599.995, 0, 0, m_span));
        // No span: the engine centers nothing, so one edge stays.
        QVERIFY(!symmetricExtent(300, 600, 300, 700, 0, 0, Span{}));
    }

    void theSpanCrossesTheWireAsAMap()
    {
        const Span span{40, 800, true, 320};
        QCOMPARE(fromVariantMap(toVariantMap(span)), span);
        // A map without minSize (an older engine) reads as no floor.
        const Span old = fromVariantMap({{QStringLiteral("low"), 40}, {QStringLiteral("extent"), 800}});
        QVERIFY(old.isValid());
        QCOMPARE(old.minSize, 0);
        QVERIFY(toVariantMap(Span{}).isEmpty());
        QVERIFY(!fromVariantMap({}).isValid());
        QVERIFY(!fromVariantMap({{QStringLiteral("low"), 10}}).isValid());
        QVERIFY(!fromVariantMap({{QStringLiteral("low"), 10}, {QStringLiteral("extent"), -5}}).isValid());
    }
};

QTEST_GUILESS_MAIN(TestCenteredResize)
#include "test_centeredresize.moc"
