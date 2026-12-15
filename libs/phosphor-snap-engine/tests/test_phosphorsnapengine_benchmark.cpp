// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorSnapEngine/SnapState.h>

#include <QSet>
#include <QString>
#include <QStringList>
#include <QTest>
#include <QUuid>
#include <QVector>

using namespace PhosphorSnapEngine;

namespace {

constexpr int kWindowCount = 64;
constexpr int kZoneCount = 8;
constexpr int kDesktopCount = 4;

struct BenchFixture
{
    QString screenId = QStringLiteral("DP-1");
    QStringList windowIds;
    QStringList zoneIds;
    QSet<QString> aliveSet;

    BenchFixture()
    {
        windowIds.reserve(kWindowCount);
        aliveSet.reserve(kWindowCount);
        for (int i = 0; i < kWindowCount; ++i) {
            const QString id = QStringLiteral("app%1|uuid-%2").arg(i % 8).arg(i, 4, 10, QLatin1Char('0'));
            windowIds.append(id);
            aliveSet.insert(id);
        }
        zoneIds.reserve(kZoneCount);
        for (int z = 0; z < kZoneCount; ++z) {
            zoneIds.append(QUuid::createUuid().toString());
        }
    }

    void populate(SnapState& state) const
    {
        for (int i = 0; i < kWindowCount; ++i) {
            state.assignWindowToZone(windowIds[i], zoneIds[i % kZoneCount], screenId, (i % kDesktopCount) + 1);
        }
    }
};

} // namespace

class TestPhosphorSnapEngineBenchmark : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void assignAndReassign64Windows();
    void queryWindowStateHotLoop();
    void queryWindowStateByHandleHotLoop();
    void windowsInZoneQueries();
    void windowsInZoneIntoQueries();
    void windowsOnScreenAndDesktopQueries();
    void buildOccupiedZoneSetQueries();
    void collectOccupiedZonesIntoQueries();
    void floatUnfloatCycle64Windows();
    void pruneNoStale64Windows();
    void migrate64WindowsBetweenStores();
};

void TestPhosphorSnapEngineBenchmark::assignAndReassign64Windows()
{
    const BenchFixture fx;
    SnapState state(fx.screenId);
    fx.populate(state);

    int shift = 1;
    qint64 sink = 0;
    QBENCHMARK {
        qint64 iterSink = 0;
        for (int i = 0; i < kWindowCount; ++i) {
            const QString& z = fx.zoneIds[(i + shift) % kZoneCount];
            state.assignWindowToZone(fx.windowIds[i], z, fx.screenId, (i % kDesktopCount) + 1);
        }
        iterSink += state.windowCount();
        shift = (shift + 1) % kZoneCount;
        sink = iterSink;
    }
    QVERIFY(sink == kWindowCount);
}

void TestPhosphorSnapEngineBenchmark::queryWindowStateHotLoop()
{
    const BenchFixture fx;
    SnapState state(fx.screenId);
    fx.populate(state);

    qint64 sink = 0;
    QBENCHMARK {
        qint64 iterSink = 0;
        for (int i = 0; i < kWindowCount; ++i) {
            const QString& w = fx.windowIds[i];
            iterSink += state.containsWindow(w) ? 1 : 0;
            iterSink += state.isWindowSnapped(w) ? 1 : 0;
            iterSink += state.isFloating(w) ? 1 : 0;
            iterSink += state.desktopForWindow(w);
            iterSink += state.zoneForWindow(w).size();
            iterSink += state.screenForWindow(w).size();
        }
        iterSink += state.windowCount();
        sink = iterSink;
    }
    QVERIFY(sink > 0);
}

void TestPhosphorSnapEngineBenchmark::queryWindowStateByHandleHotLoop()
{
    const BenchFixture fx;
    SnapState state(fx.screenId);
    state.reserve(kWindowCount);
    fx.populate(state);

    QVector<SnapWindowHandle> handles;
    handles.reserve(kWindowCount);
    for (int i = 0; i < kWindowCount; ++i) {
        handles.append(state.findHandle(fx.windowIds[i]));
    }

    const SnapStateTable& table = state.table();
    qint64 sink = 0;
    QBENCHMARK {
        qint64 iterSink = 0;
        for (int i = 0; i < kWindowCount; ++i) {
            const SnapWindowHandle h = handles[i];
            iterSink += table.containsWindow(h) ? 1 : 0;
            iterSink += table.isSnapped(h) ? 1 : 0;
            iterSink += table.isFloating(h) ? 1 : 0;
            iterSink += table.desktop(h);
            iterSink += table.primaryZoneView(h).size();
            iterSink += table.screenView(h).size();
        }
        iterSink += table.managedWindowCount();
        sink = iterSink;
    }
    QVERIFY(sink > 0);
}

void TestPhosphorSnapEngineBenchmark::windowsInZoneQueries()
{
    const BenchFixture fx;
    SnapState state(fx.screenId);
    fx.populate(state);

    qint64 sink = 0;
    QBENCHMARK {
        qint64 iterSink = 0;
        for (int z = 0; z < kZoneCount; ++z) {
            iterSink += state.windowsInZone(fx.zoneIds[z]).size();
        }
        sink = iterSink;
    }
    QCOMPARE(sink, qint64(kWindowCount));
}

void TestPhosphorSnapEngineBenchmark::windowsInZoneIntoQueries()
{
    const BenchFixture fx;
    SnapState state(fx.screenId);
    fx.populate(state);

    const SnapStateTable& table = state.table();
    QStringList scratch;
    scratch.reserve(kWindowCount);

    qint64 sink = 0;
    QBENCHMARK {
        qint64 iterSink = 0;
        for (int z = 0; z < kZoneCount; ++z) {
            table.windowsInZoneInto(fx.zoneIds[z], scratch);
            iterSink += scratch.size();
        }
        sink = iterSink;
    }
    QCOMPARE(sink, qint64(kWindowCount));
}

void TestPhosphorSnapEngineBenchmark::windowsOnScreenAndDesktopQueries()
{
    const BenchFixture fx;
    SnapState state(fx.screenId);
    fx.populate(state);

    qint64 sink = 0;
    QBENCHMARK {
        qint64 iterSink = 0;
        for (int d = 1; d <= kDesktopCount; ++d) {
            iterSink += state.windowsOnScreenAndDesktop(fx.screenId, d).size();
        }
        sink = iterSink;
    }
    QCOMPARE(sink, qint64(kWindowCount));
}

void TestPhosphorSnapEngineBenchmark::buildOccupiedZoneSetQueries()
{
    const BenchFixture fx;
    SnapState state(fx.screenId);
    fx.populate(state);

    qint64 sink = 0;
    QBENCHMARK {
        qint64 iterSink = 0;
        for (int d = 1; d <= kDesktopCount; ++d) {
            iterSink += state.buildOccupiedZoneSet(fx.screenId, d).size();
        }
        sink = iterSink;
    }
    QVERIFY(sink > 0);
}

void TestPhosphorSnapEngineBenchmark::collectOccupiedZonesIntoQueries()
{
    const BenchFixture fx;
    SnapState state(fx.screenId);
    fx.populate(state);

    const SnapStateTable& table = state.table();
    QSet<QString> scratch;
    scratch.reserve(kZoneCount);

    qint64 sink = 0;
    QBENCHMARK {
        qint64 iterSink = 0;
        for (int d = 1; d <= kDesktopCount; ++d) {
            table.collectOccupiedZonesInto(fx.screenId, d, scratch);
            iterSink += scratch.size();
        }
        sink = iterSink;
    }
    QVERIFY(sink > 0);
}

void TestPhosphorSnapEngineBenchmark::floatUnfloatCycle64Windows()
{
    const BenchFixture fx;
    SnapState state(fx.screenId);
    fx.populate(state);

    qint64 sink = 0;
    QBENCHMARK {
        qint64 iterSink = 0;
        for (int i = 0; i < kWindowCount; ++i) {
            const QString& w = fx.windowIds[i];
            const auto un = state.unsnapForFloat(w);
            state.setFloatingOnScreen(w, fx.screenId, (i % kDesktopCount) + 1);
            iterSink += un.wasAssigned ? 1 : 0;
        }
        for (int i = 0; i < kWindowCount; ++i) {
            const QString& w = fx.windowIds[i];
            const QStringList zones = state.preFloatZones(w);
            state.assignWindowToZones(w, zones, fx.screenId, (i % kDesktopCount) + 1);
            state.clearPreFloatZone(w);
            iterSink += zones.size();
        }
        sink = iterSink;
    }
    QCOMPARE(sink, qint64(kWindowCount * 2));
}

void TestPhosphorSnapEngineBenchmark::pruneNoStale64Windows()
{
    const BenchFixture fx;
    SnapState state(fx.screenId);
    fx.populate(state);

    qint64 sink = 0;
    QBENCHMARK {
        sink = state.pruneStaleAssignments(fx.aliveSet);
    }
    QCOMPARE(sink, qint64(0));
}

void TestPhosphorSnapEngineBenchmark::migrate64WindowsBetweenStores()
{
    const BenchFixture fx;
    SnapState stateA(fx.screenId);
    SnapState stateB(QStringLiteral("HDMI-1"));
    fx.populate(stateA);

    bool forward = true;
    qint64 sink = 0;
    QBENCHMARK {
        SnapState& src = forward ? stateA : stateB;
        SnapState& dst = forward ? stateB : stateA;
        const QString dstScreen = dst.screenId();
        for (int i = 0; i < kWindowCount; ++i) {
            src.migrateWindowTo(&dst, fx.windowIds[i], dstScreen);
        }
        sink = dst.windowCount();
        forward = !forward;
    }
    QCOMPARE(sink, qint64(kWindowCount));
}

QTEST_GUILESS_MAIN(TestPhosphorSnapEngineBenchmark)
#include "test_phosphorsnapengine_benchmark.moc"
