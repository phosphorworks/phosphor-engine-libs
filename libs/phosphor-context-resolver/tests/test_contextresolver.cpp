// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorContext/ContextResolver.h>
#include <PhosphorContext/IContextInputs.h>

#include <QObject>
#include <QString>
#include <QTest>

#include <set>
#include <tuple>

using PhosphorContext::ContextHandle;
using PhosphorContext::ContextResolver;
using PhosphorContext::DisabledReason;
using PhosphorContext::IContextGateSource;
using PhosphorContext::IModeProvider;
using PhosphorContext::IWorkspaceState;
using PhosphorZones::AssignmentEntry;

namespace {

/// Mutable test fake — the test scenario sets fields directly to drive
/// the resolver. No QObject so we can construct one in test stack scope.
class FakeWorkspaceState : public IWorkspaceState
{
public:
    int desktop = 0;
    QString act;

    int currentVirtualDesktop() const override
    {
        return desktop;
    }
    QString currentActivity() const override
    {
        return act;
    }
};

class FakeModeProvider : public IModeProvider
{
public:
    QHash<QString, AssignmentEntry::Mode> modes;
    AssignmentEntry::Mode fallback = AssignmentEntry::Snapping;

    AssignmentEntry::Mode modeFor(const QString& screenId) const override
    {
        // Unknown screen id → documented fallback (per IModeProvider's
        // contract). Tests asserting fallback behavior leave the hash
        // empty and read the fallback directly.
        return modes.value(screenId, fallback);
    }
};

/// Programmable gate source — every check returns whatever the test
/// scenario sets in the corresponding `*Hits` set. Allows isolating one
/// leg of the cascade per test case.
class FakeGateSource : public IContextGateSource
{
public:
    // std::set/tuple instead of QSet because QHash needs a qHash overload
    // for tuple<...>; std::tuple has a built-in operator< that std::set
    // uses out of the box. The (int) cast on Mode keeps the lookup-key
    // type stable across enum-value additions.
    std::set<std::tuple<int, QString>> monitorDisabled;
    std::set<std::tuple<int, QString, int>> desktopDisabled;
    std::set<std::tuple<int, QString, QString>> activityDisabled;
    std::set<std::tuple<int, QString, int, QString>> locked;

    bool isMonitorDisabled(AssignmentEntry::Mode mode, const QString& screenId) const override
    {
        return monitorDisabled.count(std::make_tuple(static_cast<int>(mode), screenId)) > 0;
    }
    bool isDesktopDisabled(AssignmentEntry::Mode mode, const QString& screenId, int desktop) const override
    {
        return desktopDisabled.count(std::make_tuple(static_cast<int>(mode), screenId, desktop)) > 0;
    }
    bool isActivityDisabled(AssignmentEntry::Mode mode, const QString& screenId, const QString& activity) const override
    {
        return activityDisabled.count(std::make_tuple(static_cast<int>(mode), screenId, activity)) > 0;
    }
    bool isContextLocked(AssignmentEntry::Mode mode, const QString& screenId, int desktop,
                         const QString& activity) const override
    {
        return locked.count(std::make_tuple(static_cast<int>(mode), screenId, desktop, activity)) > 0;
    }
};

} // namespace

class TestContextResolver : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void handleForCapturesAllThreeAxes()
    {
        FakeWorkspaceState ws;
        ws.desktop = 3;
        ws.act = QStringLiteral("activity-a");
        FakeModeProvider mp;
        mp.modes[QStringLiteral("HDMI-1")] = AssignmentEntry::Autotile;
        FakeGateSource gs;
        ContextResolver resolver(&ws, &mp, &gs);

        const auto handle = resolver.handleFor(QStringLiteral("HDMI-1"));
        QCOMPARE(handle.screenId, QStringLiteral("HDMI-1"));
        QCOMPARE(handle.virtualDesktop, 3);
        QCOMPARE(handle.activity, QStringLiteral("activity-a"));
        QCOMPARE(handle.mode, AssignmentEntry::Autotile);
    }

    void handleForEmptyScreenFallsBackToDefaultMode()
    {
        FakeWorkspaceState ws;
        FakeModeProvider mp;
        FakeGateSource gs;
        ContextResolver resolver(&ws, &mp, &gs);

        const auto handle = resolver.handleFor(QString());
        QCOMPARE(handle.screenId, QString());
        QCOMPARE(handle.mode, AssignmentEntry::Snapping);
    }

    void globalHandleHasNoScreenButSnapshotsWorkspace()
    {
        FakeWorkspaceState ws;
        ws.desktop = 2;
        ws.act = QStringLiteral("activity-b");
        FakeModeProvider mp;
        FakeGateSource gs;
        ContextResolver resolver(&ws, &mp, &gs);

        const auto handle = resolver.globalHandle();
        QCOMPARE(handle.screenId, QString());
        QCOMPARE(handle.virtualDesktop, 2);
        QCOMPARE(handle.activity, QStringLiteral("activity-b"));
        QCOMPARE(handle.mode, AssignmentEntry::Snapping);
    }

    void handleForModeOverridesProvider()
    {
        FakeWorkspaceState ws;
        FakeModeProvider mp;
        mp.modes[QStringLiteral("HDMI-1")] = AssignmentEntry::Snapping;
        FakeGateSource gs;
        ContextResolver resolver(&ws, &mp, &gs);

        const auto handle = resolver.handleForMode(QStringLiteral("HDMI-1"), AssignmentEntry::Autotile);
        QCOMPARE(handle.screenId, QStringLiteral("HDMI-1"));
        QCOMPARE(handle.mode, AssignmentEntry::Autotile);
    }

    void globalHandleDefaultsToModeProviderEmptyScreenContract()
    {
        // `globalHandle` delegates the "no-screen → default mode" decision
        // to `IModeProvider::modeFor(QString())` instead of hardcoding
        // Snapping; a regression that re-hardcoded the resolver-side
        // fallback would pass `globalHandleHasNoScreenButSnapshotsWorkspace`
        // (which uses the default Snapping fallback) but fail this test.
        FakeWorkspaceState ws;
        FakeModeProvider mp;
        mp.fallback = AssignmentEntry::Autotile;
        FakeGateSource gs;
        ContextResolver resolver(&ws, &mp, &gs);

        const auto handle = resolver.globalHandle();
        QCOMPARE(handle.mode, AssignmentEntry::Autotile);
    }

    void handleForPersistedClampsNegativeVirtualDesktop()
    {
        // Persisted-on-disk virtualDesktop comes through a system boundary
        // — a hand-edited config with a negative value must clamp to 0
        // (the "pinned across all desktops" sentinel) rather than reach
        // the IContextGateSource adapter with an undefined value.
        FakeWorkspaceState ws;
        FakeModeProvider mp;
        FakeGateSource gs;
        ContextResolver resolver(&ws, &mp, &gs);

        const auto handle =
            resolver.handleForPersisted(QStringLiteral("HDMI-1"), /*virtualDesktop=*/-5, QStringLiteral("act"));
        QCOMPARE(handle.virtualDesktop, 0);
    }

    void handleForPersistedResolvesModeFromCurrentRouting()
    {
        // Persisted (desktop, activity) come from disk; mode is the
        // screen's CURRENT routing. So `handleForPersisted("HDMI-1", 3, act)`
        // on a screen the mode provider routes to Autotile must yield a
        // handle whose `mode == Autotile`, even though the caller did
        // not pass any Mode argument.
        FakeWorkspaceState ws;
        FakeModeProvider mp;
        mp.modes[QStringLiteral("HDMI-1")] = AssignmentEntry::Autotile;
        FakeGateSource gs;
        ContextResolver resolver(&ws, &mp, &gs);

        const auto handle = resolver.handleForPersisted(QStringLiteral("HDMI-1"), 3, QStringLiteral("act"));
        QCOMPARE(handle.mode, AssignmentEntry::Autotile);
        QCOMPARE(handle.virtualDesktop, 3);
        QCOMPARE(handle.activity, QStringLiteral("act"));
    }

    void disabledReasonNotDisabledByDefault()
    {
        FakeWorkspaceState ws;
        FakeModeProvider mp;
        FakeGateSource gs;
        ContextResolver resolver(&ws, &mp, &gs);

        const auto handle = resolver.handleFor(QStringLiteral("HDMI-1"));
        QCOMPARE(resolver.disabledReason(handle), DisabledReason::NotDisabled);
        QVERIFY(!resolver.isDisabled(handle));
    }

    void disabledReasonReturnsMonitorWhenMonitorTrips()
    {
        FakeWorkspaceState ws;
        FakeModeProvider mp;
        FakeGateSource gs;
        gs.monitorDisabled.insert(
            std::make_tuple(static_cast<int>(AssignmentEntry::Snapping), QStringLiteral("HDMI-1")));
        ContextResolver resolver(&ws, &mp, &gs);

        const auto handle = resolver.handleFor(QStringLiteral("HDMI-1"));
        QCOMPARE(resolver.disabledReason(handle), DisabledReason::MonitorDisabled);
        QVERIFY(resolver.isDisabled(handle));
    }

    void disabledReasonMonitorShortCircuitsDesktopAndActivity()
    {
        // All three legs would trip — verify the cascade reports only
        // the highest-priority one.
        FakeWorkspaceState ws;
        ws.desktop = 2;
        ws.act = QStringLiteral("activity-a");
        FakeModeProvider mp;
        FakeGateSource gs;
        const int snapping = static_cast<int>(AssignmentEntry::Snapping);
        gs.monitorDisabled.insert(std::make_tuple(snapping, QStringLiteral("HDMI-1")));
        gs.desktopDisabled.insert(std::make_tuple(snapping, QStringLiteral("HDMI-1"), 2));
        gs.activityDisabled.insert(std::make_tuple(snapping, QStringLiteral("HDMI-1"), QStringLiteral("activity-a")));
        ContextResolver resolver(&ws, &mp, &gs);

        const auto handle = resolver.handleFor(QStringLiteral("HDMI-1"));
        QCOMPARE(resolver.disabledReason(handle), DisabledReason::MonitorDisabled);
    }

    void disabledReasonReturnsDesktopWhenOnlyDesktopTrips()
    {
        FakeWorkspaceState ws;
        ws.desktop = 5;
        FakeModeProvider mp;
        FakeGateSource gs;
        gs.desktopDisabled.insert(
            std::make_tuple(static_cast<int>(AssignmentEntry::Snapping), QStringLiteral("HDMI-1"), 5));
        ContextResolver resolver(&ws, &mp, &gs);

        const auto handle = resolver.handleFor(QStringLiteral("HDMI-1"));
        QCOMPARE(resolver.disabledReason(handle), DisabledReason::DesktopDisabled);
    }

    void disabledReasonReturnsActivityWhenOnlyActivityTrips()
    {
        FakeWorkspaceState ws;
        ws.act = QStringLiteral("activity-z");
        FakeModeProvider mp;
        FakeGateSource gs;
        gs.activityDisabled.insert(std::make_tuple(static_cast<int>(AssignmentEntry::Snapping),
                                                   QStringLiteral("HDMI-1"), QStringLiteral("activity-z")));
        ContextResolver resolver(&ws, &mp, &gs);

        const auto handle = resolver.handleFor(QStringLiteral("HDMI-1"));
        QCOMPARE(resolver.disabledReason(handle), DisabledReason::ActivityDisabled);
    }

    void disabledReasonRespectsModeAxis()
    {
        // A monitor disabled for Snapping is NOT disabled for Autotile —
        // each mode has its own list.
        FakeWorkspaceState ws;
        FakeModeProvider mp;
        FakeGateSource gs;
        gs.monitorDisabled.insert(
            std::make_tuple(static_cast<int>(AssignmentEntry::Snapping), QStringLiteral("HDMI-1")));
        ContextResolver resolver(&ws, &mp, &gs);

        const auto snapHandle = resolver.handleForMode(QStringLiteral("HDMI-1"), AssignmentEntry::Snapping);
        const auto autoHandle = resolver.handleForMode(QStringLiteral("HDMI-1"), AssignmentEntry::Autotile);
        QCOMPARE(resolver.disabledReason(snapHandle), DisabledReason::MonitorDisabled);
        QCOMPARE(resolver.disabledReason(autoHandle), DisabledReason::NotDisabled);
    }

    void isLockedRoutesThroughGateSource()
    {
        FakeWorkspaceState ws;
        ws.desktop = 1;
        ws.act = QStringLiteral("activity-a");
        FakeModeProvider mp;
        FakeGateSource gs;
        gs.locked.insert(std::make_tuple(static_cast<int>(AssignmentEntry::Snapping), QStringLiteral("HDMI-1"), 1,
                                         QStringLiteral("activity-a")));
        ContextResolver resolver(&ws, &mp, &gs);

        const auto handle = resolver.handleFor(QStringLiteral("HDMI-1"));
        QVERIFY(resolver.isLocked(handle));
    }

    void isGatedCombinesDisableAndLock()
    {
        FakeWorkspaceState ws;
        FakeModeProvider mp;
        FakeGateSource gs;
        ContextResolver resolver(&ws, &mp, &gs);

        const auto clean = resolver.handleFor(QStringLiteral("HDMI-1"));
        QVERIFY(!resolver.isGated(clean));

        // Disabled alone → gated.
        gs.monitorDisabled.insert(
            std::make_tuple(static_cast<int>(AssignmentEntry::Snapping), QStringLiteral("HDMI-1")));
        QVERIFY(resolver.isGated(resolver.handleFor(QStringLiteral("HDMI-1"))));

        // Disabled cleared, locked alone → still gated.
        gs.monitorDisabled.clear();
        gs.locked.insert(
            std::make_tuple(static_cast<int>(AssignmentEntry::Snapping), QStringLiteral("HDMI-1"), 0, QString()));
        QVERIFY(resolver.isGated(resolver.handleFor(QStringLiteral("HDMI-1"))));

        // Both clear → not gated.
        gs.locked.clear();
        QVERIFY(!resolver.isGated(resolver.handleFor(QStringLiteral("HDMI-1"))));
    }

    void rawWorkspaceAccessorsMatchSnapshot()
    {
        FakeWorkspaceState ws;
        ws.desktop = 4;
        ws.act = QStringLiteral("activity-c");
        FakeModeProvider mp;
        FakeGateSource gs;
        ContextResolver resolver(&ws, &mp, &gs);

        QCOMPARE(resolver.currentVirtualDesktop(), 4);
        QCOMPARE(resolver.currentActivity(), QStringLiteral("activity-c"));
    }

    void arbitraryModeIdAndLegacyEnumParity()
    {
        class StringModeProvider : public IModeProvider
        {
        public:
            QHash<QString, QString> modeIds;
            QString fallback = QStringLiteral("snapping");
            mutable int calls = 0;

            AssignmentEntry::Mode modeFor(const QString& screenId) const override
            {
                ++calls;
                return PhosphorZones::modeFromWireString(modeIds.value(screenId, fallback))
                    .value_or(AssignmentEntry::Snapping);
            }
            QString modeIdFor(const QString& screenId) const override
            {
                ++calls;
                return modeIds.value(screenId, fallback);
            }
        };

        class StringGateSource : public IContextGateSource
        {
        public:
            std::set<std::tuple<QString, QString>> monitorDisabled;
            std::set<std::tuple<QString, QString, int>> desktopDisabled;
            std::set<std::tuple<QString, QString, QString>> activityDisabled;
            std::set<std::tuple<QString, QString, int, QString>> locked;

            bool isMonitorDisabled(AssignmentEntry::Mode mode, const QString& screenId) const override
            {
                return isMonitorDisabledForMode(PhosphorZones::modeToWireString(mode), screenId);
            }
            bool isDesktopDisabled(AssignmentEntry::Mode mode, const QString& screenId, int desktop) const override
            {
                return isDesktopDisabledForMode(PhosphorZones::modeToWireString(mode), screenId, desktop);
            }
            bool isActivityDisabled(AssignmentEntry::Mode mode, const QString& screenId,
                                    const QString& activity) const override
            {
                return isActivityDisabledForMode(PhosphorZones::modeToWireString(mode), screenId, activity);
            }
            bool isContextLocked(AssignmentEntry::Mode mode, const QString& screenId, int desktop,
                                 const QString& activity) const override
            {
                return isContextLockedForMode(PhosphorZones::modeToWireString(mode), screenId, desktop, activity);
            }
            bool isMonitorDisabledForMode(const QString& modeId, const QString& screenId) const override
            {
                return monitorDisabled.count(std::make_tuple(modeId, screenId)) > 0;
            }
            bool isDesktopDisabledForMode(const QString& modeId, const QString& screenId, int desktop) const override
            {
                return desktopDisabled.count(std::make_tuple(modeId, screenId, desktop)) > 0;
            }
            bool isActivityDisabledForMode(const QString& modeId, const QString& screenId,
                                           const QString& activity) const override
            {
                return activityDisabled.count(std::make_tuple(modeId, screenId, activity)) > 0;
            }
            bool isContextLockedForMode(const QString& modeId, const QString& screenId, int desktop,
                                        const QString& activity) const override
            {
                return locked.count(std::make_tuple(modeId, screenId, desktop, activity)) > 0;
            }
        };

        FakeWorkspaceState ws;
        ws.desktop = 2;
        ws.act = QStringLiteral("act-1");
        StringModeProvider mp;
        mp.modeIds[QStringLiteral("DP-1")] = QStringLiteral("monocle");
        StringGateSource gs;
        gs.monitorDisabled.insert(std::make_tuple(QStringLiteral("monocle"), QStringLiteral("DP-1")));
        gs.desktopDisabled.insert(std::make_tuple(QStringLiteral("monocle"), QStringLiteral("DP-3"), 2));
        gs.activityDisabled.insert(
            std::make_tuple(QStringLiteral("monocle"), QStringLiteral("DP-4"), QStringLiteral("act-1")));
        gs.locked.insert(
            std::make_tuple(QStringLiteral("monocle"), QStringLiteral("DP-2"), 2, QStringLiteral("act-1")));

        ContextResolver resolver(&ws, &mp, &gs);

        // handleFor captures custom 4th modeId from modeIdFor().
        const ContextHandle monocleHandle = resolver.handleFor(QStringLiteral("DP-1"));
        QCOMPARE(monocleHandle.modeId, QStringLiteral("monocle"));
        QCOMPARE(monocleHandle.effectiveModeId(), QStringLiteral("monocle"));
        QCOMPARE(resolver.disabledReason(monocleHandle), DisabledReason::MonitorDisabled);
        QVERIFY(resolver.isDisabled(monocleHandle));

        // Custom-mode desktop and activity disable gates route cleanly.
        const ContextHandle dp3Monocle = resolver.handleForModeId(QStringLiteral("DP-3"), QStringLiteral("monocle"));
        QCOMPARE(resolver.disabledReason(dp3Monocle), DisabledReason::DesktopDisabled);
        const ContextHandle dp4Monocle = resolver.handleForModeId(QStringLiteral("DP-4"), QStringLiteral("monocle"));
        QCOMPARE(resolver.disabledReason(dp4Monocle), DisabledReason::ActivityDisabled);

        // globalHandle() and handleForPersisted() carry custom modeId from IModeProvider.
        mp.fallback = QStringLiteral("monocle");
        const ContextHandle globalMonocle = resolver.globalHandle();
        QCOMPARE(globalMonocle.effectiveModeId(), QStringLiteral("monocle"));
        QCOMPARE(globalMonocle.screenId, QString());

        const ContextHandle persistedMonocle =
            resolver.handleForPersisted(QStringLiteral("DP-1"), 5, QStringLiteral("act-persisted"));
        QCOMPARE(persistedMonocle.effectiveModeId(), QStringLiteral("monocle"));
        QCOMPARE(persistedMonocle.virtualDesktop, 5);
        QCOMPARE(persistedMonocle.activity, QStringLiteral("act-persisted"));

        // Same screen under snapping is not disabled.
        const ContextHandle snapHandle = resolver.handleForMode(QStringLiteral("DP-1"), AssignmentEntry::Snapping);
        QCOMPARE(snapHandle.effectiveModeId(), QStringLiteral("snapping"));
        QCOMPARE(resolver.disabledReason(snapHandle), DisabledReason::NotDisabled);

        // handleForModeId overrides provider without invoking IModeProvider and honors lock gate.
        mp.calls = 0;
        const ContextHandle dp2Monocle = resolver.handleForModeId(QStringLiteral("DP-2"), QStringLiteral("monocle"));
        QCOMPARE(mp.calls, 0);
        QCOMPARE(dp2Monocle.effectiveModeId(), QStringLiteral("monocle"));
        QVERIFY(!resolver.isDisabled(dp2Monocle));
        QVERIFY(resolver.isLocked(dp2Monocle));
        QVERIFY(resolver.isGated(dp2Monocle));

        // Base IContextResolver::handleForModeId default implementation also skips handleFor() / IModeProvider.
        class DefaultHandleForModeIdResolver : public PhosphorContext::IContextResolver
        {
        public:
            mutable int handleForCalls = 0;
            mutable int handleForModeCalls = 0;

            ContextHandle handleFor(const QString& screenId) const override
            {
                ++handleForCalls;
                ContextHandle h;
                h.screenId = screenId;
                return h;
            }
            ContextHandle globalHandle() const override
            {
                return {};
            }
            ContextHandle handleForMode(const QString& screenId, AssignmentEntry::Mode mode) const override
            {
                ++handleForModeCalls;
                ContextHandle h;
                h.screenId = screenId;
                h.virtualDesktop = 7;
                h.activity = QStringLiteral("act-base");
                h.setModeId(PhosphorZones::modeToWireString(mode));
                return h;
            }
            ContextHandle handleForPersisted(const QString&, int, const QString&) const override
            {
                return {};
            }
            int currentVirtualDesktop() const override
            {
                return 7;
            }
            QString currentActivity() const override
            {
                return QStringLiteral("act-base");
            }
            DisabledReason disabledReason(const ContextHandle&) const override
            {
                return DisabledReason::NotDisabled;
            }
            bool isLocked(const ContextHandle&) const override
            {
                return false;
            }
        };
        DefaultHandleForModeIdResolver defaultResolver;
        const ContextHandle baseCustom =
            defaultResolver.handleForModeId(QStringLiteral("DP-9"), QStringLiteral("monocle"));
        QCOMPARE(defaultResolver.handleForCalls, 0);
        QCOMPARE(defaultResolver.handleForModeCalls, 1);
        QCOMPARE(baseCustom.effectiveModeId(), QStringLiteral("monocle"));
        QCOMPARE(baseCustom.virtualDesktop, 7);

        // Enum-only FakeGateSource with Snapping disabled returns NotDisabled / unlocked for a "monocle" handle.
        FakeGateSource enumOnlyGs;
        const int snappingInt = static_cast<int>(AssignmentEntry::Snapping);
        enumOnlyGs.monitorDisabled.insert(std::make_tuple(snappingInt, QStringLiteral("DP-1")));
        enumOnlyGs.desktopDisabled.insert(std::make_tuple(snappingInt, QStringLiteral("DP-1"), 2));
        enumOnlyGs.activityDisabled.insert(
            std::make_tuple(snappingInt, QStringLiteral("DP-1"), QStringLiteral("act-1")));
        enumOnlyGs.locked.insert(std::make_tuple(snappingInt, QStringLiteral("DP-1"), 2, QStringLiteral("act-1")));
        ContextResolver enumResolver(&ws, &mp, &enumOnlyGs);
        const ContextHandle enumMonocle =
            enumResolver.handleForModeId(QStringLiteral("DP-1"), QStringLiteral("monocle"));
        QCOMPARE(enumResolver.disabledReason(enumMonocle), DisabledReason::NotDisabled);
        QVERIFY(!enumResolver.isLocked(enumMonocle));
        QVERIFY(!enumResolver.isGated(enumMonocle));

        // Invalid setModeId("BAD") is rejected. Direct invalid modeId and legacy mode mutations behave coherently.
        ContextHandle validated = dp2Monocle;
        validated.setModeId(QStringLiteral("BAD"));
        QCOMPARE(validated.effectiveModeId(), QStringLiteral("monocle"));
        validated.mode = AssignmentEntry::Autotile;
        QCOMPARE(validated.effectiveModeId(), QStringLiteral("autotile"));
        validated.modeId = QStringLiteral("INVALID_DIRECT");
        QCOMPARE(validated.effectiveModeId(), QStringLiteral("autotile"));

        // Parity between handleForMode(Autotile) and handleForModeId("autotile"),
        // plus direct legacy ContextHandle aggregate initialization and mutation.
        const ContextHandle enumAuto = resolver.handleForMode(QStringLiteral("DP-2"), AssignmentEntry::Autotile);
        const ContextHandle strAuto = resolver.handleForModeId(QStringLiteral("DP-2"), QStringLiteral("autotile"));
        QCOMPARE(enumAuto, strAuto);
        QCOMPARE(enumAuto.mode, AssignmentEntry::Autotile);
        QCOMPARE(strAuto.mode, AssignmentEntry::Autotile);

        ContextHandle legacyAggregate{QStringLiteral("DP-2"), 2, QStringLiteral("act-1"), AssignmentEntry::Autotile};
        QCOMPARE(legacyAggregate, strAuto);
        legacyAggregate.mode = AssignmentEntry::Scrolling;
        QCOMPARE(legacyAggregate.effectiveModeId(), QStringLiteral("scrolling"));
    }
};

QTEST_GUILESS_MAIN(TestContextResolver)
#include "test_contextresolver.moc"
