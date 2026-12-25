// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_settings_catalog.cpp
 * @brief SettingsCatalog owns the virtual desktops and the activities.
 *
 * The IPC replies of the placement host become state through two plain
 * functions, so the first cases pin them with hand-made replies: a failed or
 * malformed reply gives the fallback of its half, and the count says whether
 * it came from the host. The remaining cases drive the catalog over a real
 * LayoutStore.
 */

#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTest>

#include "helpers/IsolatedConfigGuard.h"
#include "pages/settingscatalog.h"
#include "placementsettingsnamespace.h"
#include "services/layoutstore.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/LayoutBundleBuilder.h>
#include <PhosphorIpc/IpcClient.h>
#include <PhosphorLayoutApi/LayoutSourceBundle.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplateStore.h>

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

PhosphorIpc::IpcReply okReply(const QJsonValue& value)
{
    PhosphorIpc::IpcReply r;
    r.result = value;
    return r;
}

PhosphorIpc::IpcReply errorReply(const QString& code = QStringLiteral("NOT_CONNECTED"))
{
    PhosphorIpc::IpcReply r;
    r.errorCode = code;
    r.errorMessage = QStringLiteral("no host");
    return r;
}

struct Store
{
    PhosphorTiles::AlgorithmRegistry algorithms{nullptr};
    PhosphorZones::ScrollingTemplateStore templates{ConfigDefaults::scrollingTemplatesSubdir()};
    PhosphorRules::RuleStore rules{ConfigDefaults::rulesFilePath()};
    PhosphorZones::LayoutRegistry layouts{&rules, ConfigDefaults::layoutsSubdir()};
    PhosphorLayout::LayoutSourceBundle sources;
    LayoutStore store{layouts, sources, templates};

    Store()
    {
        PhosphorEngineRuntime::buildStandardLayoutSourceBundle(sources, &layouts, &algorithms, &templates);
    }
};

} // namespace

class TestSettingsCatalog : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void desktops_validIpcReply()
    {
        const QList<PhosphorPlacementIpc::DesktopInfo> list{
            {.number = 1, .id = QStringLiteral("d1"), .name = QStringLiteral("A"), .current = {}},
            {.number = 2, .id = QStringLiteral("d2"), .name = QStringLiteral("B"), .current = {}},
            {.number = 3, .id = QStringLiteral("d3"), .name = QStringLiteral("C"), .current = {}},
        };
        bool ok = false;
        QStringList ids;
        const DesktopState state = desktopStateFromIpc(okReply(PhosphorPlacementIpc::listToJson(list)), &ok, &ids);
        QVERIFY(ok);
        QCOMPARE(state.count, 3);
        QVERIFY(state.countFromDaemon);
        QCOMPARE(state.names, (QStringList{QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C")}));
        QCOMPARE(ids, (QStringList{QStringLiteral("d1"), QStringLiteral("d2"), QStringLiteral("d3")}));
    }

    /// A failed or malformed reply falls back to one desktop, which is a
    /// display value only: countFromDaemon is false.
    void desktops_failedReplyIsAFallback()
    {
        bool ok = true;
        QStringList ids;
        DesktopState state = desktopStateFromIpc(errorReply(), &ok, &ids);
        QVERIFY(!ok);
        QCOMPARE(state.count, 1);
        QVERIFY(!state.countFromDaemon);
        QVERIFY(state.names.isEmpty());
        QVERIFY(ids.isEmpty());

        state = desktopStateFromIpc(okReply(QJsonObject{}), &ok, &ids);
        QVERIFY(!ok);
        QVERIFY(!state.countFromDaemon);

        state = desktopStateFromIpc(okReply(QJsonArray{}), &ok, &ids);
        QVERIFY(!ok);
        QVERIFY(!state.countFromDaemon);
    }

    void desktops_withoutStableIdsLeavesIdsEmpty()
    {
        const QList<PhosphorPlacementIpc::DesktopInfo> list{
            {.number = 1, .id = {}, .name = QStringLiteral("Main"), .current = {}},
        };
        bool ok = false;
        QStringList ids{QStringLiteral("stale")};
        const DesktopState state = desktopStateFromIpc(okReply(PhosphorPlacementIpc::listToJson(list)), &ok, &ids);
        QVERIFY(ok);
        QCOMPARE(state.count, 1);
        QVERIFY(state.countFromDaemon);
        QVERIFY(ids.isEmpty());
    }

    void activities_validIpcReply()
    {
        PhosphorPlacementIpc::ActivityList list;
        list.available = true;
        list.current = QStringLiteral("a2");
        list.activities = {
            {.id = QStringLiteral("a1"), .name = QStringLiteral("Work"), .icon = QStringLiteral("work")},
            {.id = QStringLiteral("a2"), .name = QStringLiteral("Home"), .icon = QStringLiteral("home")},
        };
        const ActivityState state = activityStateFromIpc(okReply(list.toJson()));
        QVERIFY(state.available);
        QCOMPARE(state.activities.size(), 2);
        QCOMPARE(state.activities.at(0).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("a1"));
        QCOMPARE(state.activities.at(0).toMap().value(QStringLiteral("name")).toString(), QStringLiteral("Work"));
        QCOMPARE(state.current, QStringLiteral("a2"));
    }

    /// An error, malformed payload, or available == false clears all activities.
    void activities_failedOrUnavailableClearsAll()
    {
        QCOMPARE(activityStateFromIpc(errorReply()), ActivityState());
        QCOMPARE(activityStateFromIpc(okReply(QJsonArray{})), ActivityState());
        QCOMPARE(activityStateFromIpc(okReply(QJsonObject{})), ActivityState());

        PhosphorPlacementIpc::ActivityList unavailable;
        unavailable.available = false;
        unavailable.current = QStringLiteral("a1");
        unavailable.activities = {{.id = QStringLiteral("a1"), .name = QStringLiteral("Work"), .icon = {}}};
        QCOMPARE(activityStateFromIpc(okReply(unavailable.toJson())), ActivityState());
    }

    /// Before the first read, the catalog shows one desktop that did not come
    /// from the host, and no activities. The layouts are the store's.
    void catalog_startsWithTheFallback()
    {
        IsolatedConfigGuard guard;
        Store s;
        SettingsCatalog catalog(s.store);
        QCOMPARE(catalog.virtualDesktopCount(), 1);
        QVERIFY(!catalog.virtualDesktopCountFromDaemon());
        QVERIFY(catalog.virtualDesktopNames().isEmpty());
        QCOMPARE(catalog.desktops(), DesktopState());
        QVERIFY(!catalog.activitiesAvailable());
        QCOMPARE(catalog.layouts(), s.store.layouts());
        QCOMPARE(catalog.activeLayoutMatchOptions(), s.store.activeLayoutMatchOptions());

        QSignalSpy layoutsChanged(&catalog, &SettingsCatalog::layoutsChanged);
        Q_EMIT s.store.layoutsChanged();
        QCOMPARE(layoutsChanged.count(), 1);
    }

    /// The first ids renumber nothing. Ids that show a desktop removed
    /// announce the map from the old numbers to the new ones, by id. The same
    /// ids again, a desktop appended at the end and an empty list announce nothing.
    void catalog_desktopIdsAnnounceARenumber()
    {
        IsolatedConfigGuard guard;
        Store s;
        SettingsCatalog catalog(s.store);
        QSignalSpy renumbered(&catalog, &SettingsCatalog::desktopsRenumbered);
        const auto ids = [](std::initializer_list<const char*> letters) {
            QStringList out;
            for (const char* letter : letters) {
                out.append(QString::fromLatin1(letter));
            }
            return out;
        };

        catalog.adoptDesktopIds(ids({"a", "b", "c"}));
        QCOMPARE(renumbered.count(), 0);
        QCOMPARE(catalog.virtualDesktopIds(), ids({"a", "b", "c"}));

        catalog.adoptDesktopIds(ids({"a", "c"}));
        QCOMPARE(renumbered.count(), 1);
        const auto remap = renumbered.takeFirst().first().value<PhosphorEngine::DesktopRemap>();
        QCOMPARE(remap.map(1), 1);
        QCOMPARE(remap.map(2), 0);
        QCOMPARE(remap.map(3), 2);

        catalog.adoptDesktopIds(ids({"a", "c"}));
        catalog.adoptDesktopIds(ids({"a", "c", "d"}));
        catalog.adoptDesktopIds(QStringList());
        QCOMPARE(renumbered.count(), 0);
        QCOMPARE(catalog.virtualDesktopIds(), ids({"a", "c", "d"}));
    }

    /// After a host start with no IPC client, an unchanged state announces nothing.
    void catalog_daemonStartAnnouncesOnlyAChange()
    {
        IsolatedConfigGuard guard;
        Store s;
        SettingsCatalog catalog(s.store);
        QSignalSpy desktops(&catalog, &SettingsCatalog::virtualDesktopsChanged);
        QSignalSpy activities(&catalog, &SettingsCatalog::activitiesChanged);
        catalog.refreshAfterDaemonStart();
        QCOMPARE(desktops.count(), 0);
        QCOMPARE(activities.count(), 0);
    }
};

QTEST_MAIN(TestSettingsCatalog)
#include "test_settings_catalog.moc"
