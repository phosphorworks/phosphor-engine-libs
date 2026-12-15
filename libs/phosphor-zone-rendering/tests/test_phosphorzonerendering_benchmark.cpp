// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorZoneRendering/ZoneLabelTextureBuilder.h>
#include <PhosphorZoneRendering/ZoneShaderItem.h>

#include <QColor>
#include <QSize>
#include <QString>
#include <QTest>
#include <QVariantList>
#include <QVariantMap>

using namespace PhosphorZoneRendering;

namespace {

constexpr int kZoneCount = 16;
constexpr int kFrameCount = 64;

QVariantList makeGridZones(int highlightedIndex)
{
    QVariantList zones;
    zones.reserve(kZoneCount);
    constexpr int kCols = 4;
    constexpr int kRows = 4;
    constexpr float kW = 1920.0f / kCols;
    constexpr float kH = 1080.0f / kRows;

    for (int i = 0; i < kZoneCount; ++i) {
        const int col = i % kCols;
        const int row = i / kCols;
        QVariantMap z;
        z.insert(QStringLiteral("x"), col * kW);
        z.insert(QStringLiteral("y"), row * kH);
        z.insert(QStringLiteral("width"), kW - 8.0f);
        z.insert(QStringLiteral("height"), kH - 8.0f);
        z.insert(QStringLiteral("zoneNumber"), i + 1);
        z.insert(QStringLiteral("isHighlighted"), i == highlightedIndex);
        z.insert(QStringLiteral("shaderBorderRadius"), 10.0f);
        z.insert(QStringLiteral("shaderBorderWidth"), 2.0f);
        z.insert(QStringLiteral("fillR"), 0.1f);
        z.insert(QStringLiteral("fillG"), 0.3f);
        z.insert(QStringLiteral("fillB"), 0.7f);
        z.insert(QStringLiteral("fillA"), 0.45f);
        z.insert(QStringLiteral("borderR"), 0.2f);
        z.insert(QStringLiteral("borderG"), 0.6f);
        z.insert(QStringLiteral("borderB"), 1.0f);
        z.insert(QStringLiteral("borderA"), 0.9f);
        zones.append(z);
    }
    return zones;
}

} // namespace

class TestPhosphorZoneRenderingBenchmark : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void parseZones16x64Frames();
    void hoverSweep16Zones64Moves();
    void labelTextureBuild16Zones();
};

void TestPhosphorZoneRenderingBenchmark::parseZones16x64Frames()
{
    ZoneShaderItem item;
    item.setSize(QSizeF(1920.0, 1080.0));

    QVariantList frames[2] = {makeGridZones(0), makeGridZones(1)};
    item.setZones(frames[0]);
    item.setZones(frames[1]);

    qint64 sink = 0;
    QBENCHMARK {
        qint64 iterSink = 0;
        for (int f = 0; f < kFrameCount; ++f) {
            item.setZones(frames[f & 1]);
            iterSink += item.highlightedCount();
        }
        sink = iterSink;
    }
    QCOMPARE(sink, qint64(kFrameCount));
}

void TestPhosphorZoneRenderingBenchmark::hoverSweep16Zones64Moves()
{
    ZoneShaderItem item;
    item.setSize(QSizeF(1920.0, 1080.0));
    item.setZones(makeGridZones(-1));

    qint64 sink = 0;
    QBENCHMARK {
        qint64 iterSink = 0;
        for (int m = 0; m < kFrameCount; ++m) {
            item.setHoveredZoneIndex(m % kZoneCount);
            iterSink += item.highlightedCount();
        }
        sink = iterSink;
    }
    QCOMPARE(sink, qint64(kFrameCount));
}

void TestPhosphorZoneRenderingBenchmark::labelTextureBuild16Zones()
{
    const QVariantList zones = makeGridZones(-1);
    const QSize screenSize(1920, 1080);
    const QColor fg(255, 255, 255);
    const QColor bg(24, 28, 36);

    qint64 sink = 0;
    QBENCHMARK {
        const auto tex = ZoneLabelTextureBuilder::build(zones, screenSize, 1.0, fg, true, bg, QString(), 1.0, 700,
                                                        false, false, false);
        sink = tex.tiles.size();
    }
    QCOMPARE(sink, qint64(kZoneCount));
}

QTEST_MAIN(TestPhosphorZoneRenderingBenchmark)
#include "test_phosphorzonerendering_benchmark.moc"
