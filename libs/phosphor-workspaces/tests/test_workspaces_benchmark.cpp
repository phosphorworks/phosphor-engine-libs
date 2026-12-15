// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorWorkspaces/WorkspaceMap.h>

#include <QLoggingCategory>
#include <QTest>

namespace {

using PhosphorWorkspaces::VirtualDesktopManager;
using PhosphorWorkspaces::WorkspaceEntry;
using PhosphorWorkspaces::WorkspaceMap;

struct BenchWorld
{
    QStringList screens;
    QStringList virtualScreens;
    QStringList desktopIds;
    WorkspaceMap map;

    BenchWorld()
    {
        screens = {
            QStringLiteral("DP-1"),
            QStringLiteral("DP-2"),
            QStringLiteral("HDMI-A-1"),
            QStringLiteral("eDP-1"),
        };
        for (const QString& s : screens) {
            virtualScreens.append(s + QStringLiteral("/vs:0"));
            virtualScreens.append(s + QStringLiteral("/vs:1"));
        }
        map.setScreenOrder(screens);
        desktopIds.reserve(24);
        for (int s = 0; s < 4; ++s) {
            for (int d = 0; d < 6; ++d) {
                const int n = s * 6 + d + 1;
                const QString dId = QStringLiteral("11111111-2222-3333-4444-%1").arg(n, 12, 10, QLatin1Char('0'));
                desktopIds.append(dId);
                WorkspaceEntry e;
                e.desktopId = dId;
                e.name = (d == 0) ? QStringLiteral("main-%1").arg(s) : QString();
                e.namedId = (d == 0) ? QStringLiteral("decl-%1").arg(s) : QString();
                map.insert(screens[s], d, e);
            }
        }
    }
};

} // namespace

class TestWorkspacesBenchmark : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QLoggingCategory::setFilterRules(QStringLiteral("org.phosphor.*=false"));
    }

    void workspaceMapHotQueries24Desktops()
    {
        BenchWorld w;
        qint64 sink = 0;
        QBENCHMARK {
            qint64 acc = 0;
            for (const QString& dId : w.desktopIds) {
                acc += w.map.ownerOf(dId).size();
                acc += w.map.sliceIndexOf(dId);
                acc += w.map.entryFor(dId).desktopId.size();
            }
            for (const QString& s : w.screens) {
                acc += w.map.sliceSize(s);
                acc += static_cast<qint64>(w.map.globalPositionForInsert(s, 3));
            }
            sink = acc;
        }
        QVERIFY(sink > 0);
    }

    void workspaceMapMutateMetadata24Desktops()
    {
        BenchWorld w;
        const QString nameA = QStringLiteral("alpha");
        const QString nameB = QStringLiteral("beta");
        const QString declA = QStringLiteral("decl-a");
        const QString homeA = QStringLiteral("DP-1");
        int phase = 0;
        qint64 sink = 0;
        QBENCHMARK {
            ++phase;
            const QString& nm = (phase & 1) ? nameA : nameB;
            qint64 acc = 0;
            for (const QString& dId : w.desktopIds) {
                w.map.setName(dId, nm);
                w.map.setNamedId(dId, declA);
                w.map.setHomeScreen(dId, homeA);
                ++acc;
            }
            sink = acc;
        }
        QVERIFY(sink > 0);
    }

    void workspaceMapReorderAndAllIds()
    {
        BenchWorld w;
        int phase = 0;
        qint64 sink = 0;
        QBENCHMARK {
            ++phase;
            const int target = phase % 6;
            for (int s = 0; s < 4; ++s) {
                w.map.reorderWithinSlice(w.desktopIds[s * 6], target);
            }
            sink = w.map.allDesktopIds().size();
        }
        QCOMPARE(sink, qint64(24));
    }

    void vdmCurrentDesktopPhysicalAndVirtual()
    {
        BenchWorld w;
        VirtualDesktopManager vdm;
        for (int i = 0; i < w.screens.size(); ++i) {
            vdm.updateScreenDesktop(w.screens[i], i + 1);
        }
        qint64 sink = 0;
        QBENCHMARK {
            qint64 acc = 0;
            for (int r = 0; r < 8; ++r) {
                for (const QString& s : w.screens) {
                    acc += vdm.currentDesktopForScreen(s);
                    acc += vdm.hasScreenDesktopReport(s) ? 1 : 0;
                }
                for (const QString& vs : w.virtualScreens) {
                    acc += vdm.currentDesktopForScreen(vs);
                    acc += vdm.hasScreenDesktopReport(vs) ? 1 : 0;
                }
            }
            sink = acc;
        }
        QVERIFY(sink > 0);
    }

    void vdmCurrentDesktopSingleDesktopMode()
    {
        BenchWorld w;
        VirtualDesktopManager vdm;
        qint64 sink = 0;
        QBENCHMARK {
            qint64 acc = 0;
            for (int r = 0; r < 16; ++r) {
                for (const QString& s : w.screens) {
                    acc += vdm.currentDesktopForScreen(s);
                }
                for (const QString& vs : w.virtualScreens) {
                    acc += vdm.currentDesktopForScreen(vs);
                }
            }
            sink = acc;
        }
        QVERIFY(sink > 0);
    }
};

QTEST_GUILESS_MAIN(TestWorkspacesBenchmark)
#include "test_workspaces_benchmark.moc"
