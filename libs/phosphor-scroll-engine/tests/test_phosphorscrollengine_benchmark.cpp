// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/InteractiveResize.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorScrollEngine/ScrollStrip.h>
#include <PhosphorScrollEngine/ScrollTypes.h>

#include "scrollstriptestutils.h"

#include <QCoreApplication>
#include <QHash>
#include <QLoggingCategory>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QTest>

#include <memory>
#include <optional>

using namespace PhosphorEngine;
using namespace PhosphorScrollEngine;

namespace {

ScrollLayoutParams makeBenchParams(const QHash<QString, QSize>& floors)
{
    ScrollLayoutParams params;
    params.workArea = QRect(8, 8, 3824, 2144);
    params.rawWorkArea = QRect(0, 0, 3840, 2160);
    params.gap = 8;
    params.respectMinimumSize = true;
    params.presetColumnWidths = {0.3333333, 0.5, 0.6666667};
    params.presetWindowHeights = {0.3333333, 0.5, 0.6666667};
    params.committedFloor = [&floors](const QString& wid) -> QSize {
        return floors.value(wid, QSize{});
    };
    params.committedCrossFloor = [&floors](const QString& wid) -> int {
        return floors.value(wid, QSize{}).height();
    };
    return params;
}

ScrollStrip makeBenchStrip(const ScrollLayoutParams& params, int columnCount, QStringList& outWindowIds)
{
    ScrollStrip strip;
    outWindowIds.clear();
    int winSeq = 0;
    for (int c = 0; c < columnCount; ++c) {
        const QString firstId = QStringLiteral("org.example.app|win-%1").arg(winSeq++);
        const ColumnWidth width = (c % 3 == 0) ? ColumnWidth::makeProportion(0.5)
            : (c % 3 == 1)                     ? ColumnWidth::makePreset(0.3333333)
                                               : ColumnWidth::makeFixed(900);
        const ColumnDisplay display = (c % 5 == 0) ? ColumnDisplay::Tabbed : ColumnDisplay::Normal;
        strip.insertWindow(firstId, width, display, params, 240, 160, ScrollInsertPosition::Last);
        outWindowIds.append(firstId);

        // Add 2 stacked tiles on even columns.
        const int extraTiles = (c % 2 == 0) ? 2 : 0;
        for (int t = 0; t < extraTiles; ++t) {
            const QString tileId = QStringLiteral("org.example.app|win-%1").arg(winSeq++);
            strip.insertWindowIntoActiveColumn(tileId, width, std::nullopt, params, 200, 140);
            outWindowIds.append(tileId);
        }
    }
    strip.focusColumn(columnCount / 2, params);
    return strip;
}

} // namespace

class TestPhosphorScrollEngineBenchmark : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QLoggingCategory::setFilterRules(QStringLiteral("org.phosphor.scroll-engine=false\nphosphor.screens=false"));
    }

    void stripRelayout24Columns()
    {
        QHash<QString, QSize> floors;
        for (int i = 0; i < 64; i += 3) {
            floors.insert(QStringLiteral("org.example.app|win-%1").arg(i), QSize(320, 220));
        }
        const ScrollLayoutParams params = makeBenchParams(floors);
        QStringList windowIds;
        const ScrollStrip strip = makeBenchStrip(params, 24, windowIds);
        QCOMPARE(strip.columnCount(), 24);

        qint64 sink = 0;
        QBENCHMARK {
            const ResolvedStrip resolved = strip.relayout(params);
            sink = static_cast<qint64>(resolved.stripExtent) + static_cast<qint64>(resolved.columns.size());
        }
        QVERIFY(sink > 0);
    }

    void windowTileCrossExtentQueries()
    {
        QHash<QString, QSize> floors;
        const ScrollLayoutParams params = makeBenchParams(floors);
        QStringList windowIds;
        const ScrollStrip strip = makeBenchStrip(params, 24, windowIds);
        QVERIFY(windowIds.size() >= 32);

        qint64 sink = 0;
        QBENCHMARK {
            qint64 iterSink = 0;
            for (int i = 0; i < 32; ++i) {
                iterSink += strip.windowTileCrossExtentPx(windowIds.at(i), params);
            }
            sink = iterSink;
        }
        QVERIFY(sink > 0);
    }

    void stripModel24Columns()
    {
        QHash<QString, QSize> floors;
        const ScrollLayoutParams params = makeBenchParams(floors);
        QStringList windowIds;
        const ScrollStrip strip = makeBenchStrip(params, 24, windowIds);

        qint64 sink = 0;
        QBENCHMARK {
            const ScrollStripModel model = strip.stripModel(params);
            sink = static_cast<qint64>(model.stripExtentPx) + static_cast<qint64>(model.columns.size());
        }
        QVERIFY(sink > 0);
    }

    void interactiveResize64Frames()
    {
        auto geomProvider = [](const QString&) {
            return QRect(0, 0, 1920, 1080);
        };
        std::unique_ptr<ScrollEngine> engine(
            ScrollTestUtils::makeProviderEngine(nullptr, {QStringLiteral("S1")}, geomProvider));
        QString target;
        for (int c = 0; c < 20; ++c) {
            const QString wid = QStringLiteral("org.example.app|col-%1").arg(c);
            engine->windowOpened(wid, QStringLiteral("S1"));
            if (c == 10) {
                target = wid;
            }
        }
        engine->windowFocused(target, QStringLiteral("S1"));
        QCoreApplication::processEvents();

        const auto handle = engine->beginInteractiveResize(target, ResizeEdge::Right, QStringLiteral("S1"));
        QVERIFY(handle.has_value());

        qint64 sink = 0;
        QBENCHMARK {
            qint64 iterSink = 0;
            for (int frame = 0; frame < 64; ++frame) {
                const int dx = (frame - 32) * 4;
                const LayoutProposal prop = engine->updateInteractiveResize(*handle, QPoint(dx, 0));
                if (prop.valid && !prop.frames.isEmpty()) {
                    iterSink += prop.frames.first().geometry.width();
                }
            }
            sink = iterSink;
        }
        engine->cancelInteractiveResize(*handle);
        QVERIFY(sink > 0);
    }

    void dragInsertPreview64Ticks()
    {
        auto geomProvider = [](const QString&) {
            return QRect(0, 0, 1920, 1080);
        };
        std::unique_ptr<ScrollEngine> engine(
            ScrollTestUtils::makeProviderEngine(nullptr, {QStringLiteral("S1")}, geomProvider));
        QString target;
        for (int c = 0; c < 20; ++c) {
            const QString wid = QStringLiteral("org.example.app|col-%1").arg(c);
            engine->windowOpened(wid, QStringLiteral("S1"));
            if (c == 10) {
                target = wid;
            }
        }
        engine->windowFocused(target, QStringLiteral("S1"));
        QCoreApplication::processEvents();

        QVERIFY(engine->beginDragInsertPreview(target, QStringLiteral("S1")));

        qint64 sink = 0;
        QBENCHMARK {
            qint64 iterSink = 0;
            for (int tick = 0; tick < 64; ++tick) {
                const QPoint pt(80 + (tick * 29) % 1760, 120 + (tick * 17) % 840);
                const auto dropTarget = engine->computeDragInsertTargetAtPoint(QStringLiteral("S1"), pt);
                engine->updateDragInsertPreview(dropTarget);
                const QRect indicator = engine->dragInsertIndicatorRect(QStringLiteral("S1"));
                iterSink += indicator.width() + indicator.height();
            }
            sink = iterSink;
        }
        engine->cancelDragInsertPreview();
        QVERIFY(sink > 0);
    }
};

QTEST_GUILESS_MAIN(TestPhosphorScrollEngineBenchmark)
#include "test_phosphorscrollengine_benchmark.moc"
