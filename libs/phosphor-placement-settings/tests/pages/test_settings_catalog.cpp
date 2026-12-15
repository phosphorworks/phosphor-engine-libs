// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_settings_catalog.cpp
 * @brief SettingsCatalog owns the virtual desktops and the activities.
 *
 * The replies of the daemon become state through two plain functions, so the
 * first cases pin them with hand-made replies: a failed or empty reply gives
 * the fallback of its half, and the count says whether it came from the
 * daemon. The last cases drive the catalog over a real LayoutStore and the
 * private session bus of the test, where no daemon answers.
 */

#include <QDBusMessage>
#include <QGuiApplication>
#include <QSignalSpy>
#include <QTest>

#include "placementsettingsnamespace.h"
#include "helpers/IsolatedConfigGuard.h"
#include "pages/settingscatalog.h"
#include "services/layoutstore.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/LayoutBundleBuilder.h>
#include <PhosphorLayoutApi/LayoutSourceBundle.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplateStore.h>

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

QDBusMessage call()
{
    return QDBusMessage::createMethodCall(QStringLiteral("org.example"), QStringLiteral("/"),
                                          QStringLiteral("org.example.Iface"), QStringLiteral("method"));
}

QDBusMessage reply(const QVariant& value)
{
    return call().createReply(value);
}

QDBusMessage emptyReply()
{
    return call().createReply();
}

QDBusMessage error()
{
    return call().createErrorReply(QStringLiteral("org.example.Error"), QStringLiteral("no daemon"));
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
    void desktops_bothReplies()
    {
        bool ok = false;
        const DesktopState state =
            desktopStateFromReplies(reply(3), reply(QStringList{QStringLiteral("A"), QStringLiteral("B")}), &ok);
        QVERIFY(ok);
        QCOMPARE(state.count, 3);
        QVERIFY(state.countFromDaemon);
        QCOMPARE(state.names, (QStringList{QStringLiteral("A"), QStringLiteral("B")}));
    }

    /// A failed count falls back to one desktop, which is a display value
    /// only: countFromDaemon is false.
    void desktops_failedCountIsAFallback()
    {
        bool ok = true;
        DesktopState state = desktopStateFromReplies(error(), reply(QStringList{QStringLiteral("A")}), &ok);
        QVERIFY(!ok);
        QCOMPARE(state.count, 1);
        QVERIFY(!state.countFromDaemon);
        QCOMPARE(state.names, QStringList{QStringLiteral("A")});

        // A successful reply that carries nothing is no answer either.
        state = desktopStateFromReplies(emptyReply(), reply(QStringList()), &ok);
        QVERIFY(!ok);
        QVERIFY(!state.countFromDaemon);
    }

    /// A good count with failed names keeps the count from the daemon, but
    /// the refresh as a whole did not succeed.
    void desktops_failedNamesFailTheRefresh()
    {
        bool ok = true;
        const DesktopState state = desktopStateFromReplies(reply(4), error(), &ok);
        QVERIFY(!ok);
        QCOMPARE(state.count, 4);
        QVERIFY(state.countFromDaemon);
        QVERIFY(state.names.isEmpty());
    }

    void activities_allReplies()
    {
        const QString info = QStringLiteral(R"([{"id":"a1","name":"Work"},{"id":"a2","name":"Home"}])");
        const ActivityState state = activityStateFromReplies(reply(true), reply(info), reply(QStringLiteral("a2")));
        QVERIFY(state.available);
        QCOMPARE(state.activities.size(), 2);
        QCOMPARE(state.activities.at(0).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("a1"));
        QCOMPARE(state.current, QStringLiteral("a2"));
    }

    /// An error on the availability counts as "not available", and nothing
    /// else is read then.
    void activities_failedAvailabilityClearsAll()
    {
        const QString info = QStringLiteral(R"([{"id":"a1"}])");
        ActivityState state = activityStateFromReplies(error(), reply(info), reply(QStringLiteral("a1")));
        QCOMPARE(state, ActivityState());
        state = activityStateFromReplies(reply(false), reply(info), reply(QStringLiteral("a1")));
        QCOMPARE(state, ActivityState());
    }

    /// A failed list or current id clears that part only.
    void activities_failedPartsClear()
    {
        const QString info = QStringLiteral(R"([{"id":"a1"}])");
        ActivityState state = activityStateFromReplies(reply(true), error(), reply(QStringLiteral("a1")));
        QVERIFY(state.available);
        QVERIFY(state.activities.isEmpty());
        QCOMPARE(state.current, QStringLiteral("a1"));

        state = activityStateFromReplies(reply(true), reply(info), emptyReply());
        QCOMPARE(state.activities.size(), 1);
        QVERIFY(state.current.isEmpty());

        // A payload that is not an array clears the list.
        state = activityStateFromReplies(reply(true), reply(QStringLiteral("{}")), reply(QStringLiteral("a1")));
        QVERIFY(state.activities.isEmpty());
    }

    /// Before the first read, the catalog shows one desktop that did not come
    /// from the daemon, and no activities. The layouts are the store's.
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

    /// A daemon desktop signal reads the desktops again and announces the
    /// change. With no daemon on the bus, the count is the fallback of 1.
    void catalog_desktopSignalAnnouncesTheChange()
    {
        IsolatedConfigGuard guard;
        Store s;
        SettingsCatalog catalog(s.store);
        QSignalSpy changed(&catalog, &SettingsCatalog::virtualDesktopsChanged);
        QVERIFY(QMetaObject::invokeMethod(&catalog, "onDaemonDesktopsChanged"));
        QCOMPARE(changed.count(), 1);
        QCOMPARE(catalog.virtualDesktopCount(), 1);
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
        const auto adopt = [&catalog](const QStringList& list) {
            return QMetaObject::invokeMethod(&catalog, "onDaemonDesktopIdsChanged", Q_ARG(QStringList, list));
        };

        QVERIFY(adopt(ids({"a", "b", "c"})));
        QCOMPARE(renumbered.count(), 0);
        QCOMPARE(catalog.virtualDesktopIds(), ids({"a", "b", "c"}));

        QVERIFY(adopt(ids({"a", "c"})));
        QCOMPARE(renumbered.count(), 1);
        const auto remap = renumbered.takeFirst().first().value<PhosphorEngine::DesktopRemap>();
        QCOMPARE(remap.map(1), 1);
        QCOMPARE(remap.map(2), 0);
        QCOMPARE(remap.map(3), 2);

        QVERIFY(adopt(ids({"a", "c"})));
        QVERIFY(adopt(ids({"a", "c", "d"})));
        QVERIFY(adopt(QStringList()));
        QCOMPARE(renumbered.count(), 0);
        QCOMPARE(catalog.virtualDesktopIds(), ids({"a", "c", "d"}));
    }

    void catalog_activitySignalAnnouncesTheChange()
    {
        IsolatedConfigGuard guard;
        Store s;
        SettingsCatalog catalog(s.store);
        QSignalSpy changed(&catalog, &SettingsCatalog::activitiesChanged);
        QVERIFY(QMetaObject::invokeMethod(&catalog, "onDaemonActivitiesChanged"));
        QCOMPARE(changed.count(), 1);
    }

    /// After a daemon start, an unchanged state announces nothing.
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
