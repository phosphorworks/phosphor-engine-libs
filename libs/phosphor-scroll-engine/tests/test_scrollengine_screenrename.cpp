// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The scroll engine's screen rename. The identifier of an output flips between
// its bare and its connector-qualified spelling when a monitor of the same
// model connects or leaves. The output stays connected, so every strip of it,
// on every desktop, its stashed structure and its rule overrides follow the
// new id. One strip per desktop names the context it came from.

#include <PhosphorScrollEngine/ScrollEngine.h>

#include "scrollstriptestutils.h"

#include <QJsonObject>
#include <QSignalSpy>
#include <QtTest>

using namespace PhosphorScrollEngine;

using ScrollTestUtils::makeProviderEngine;
namespace Ax = ScrollTestUtils::Ax;

namespace {

const QString kBare = QStringLiteral("TST:Twin:1");
const QString kQualified = QStringLiteral("TST:Twin:1/DP-2");
const QString kPrefixSibling = QStringLiteral("TST:Twin:10");

QString vs(const QString& screenId, int index)
{
    return screenId + QStringLiteral("/vs:") + QString::number(index);
}

/// The windows of the strip @p screenId shows on @p desktop.
QStringList windowsOn(ScrollEngine* engine, const QString& screenId, int desktop)
{
    engine->setCurrentDesktopForScreen(screenId, desktop);
    return engine->managedWindowOrder(screenId);
}

/// On each of @p screens: desktop 2 holds a, b, c (b widened), desktop 3
/// holds d, and the screen shows desktop 1 with e alone. Window ids carry the
/// screen's index so two screens never share one.
void stage(ScrollEngine* engine, const QStringList& screens)
{
    for (qsizetype i = 0; i < screens.size(); ++i) {
        const QString& screen = screens.at(i);
        const auto id = [i](const char* name) {
            return QStringLiteral("app|%1%2").arg(QString::fromLatin1(name)).arg(i);
        };
        engine->setCurrentDesktopForScreen(screen, 2);
        for (const char* name : {"a", "b", "c"}) {
            engine->windowOpened(id(name), screen, 0, 0);
        }
        engine->windowFocused(id("b"), screen);
        engine->adjustColumnWidth(10.0, screen);
        engine->setCurrentDesktopForScreen(screen, 3);
        engine->windowOpened(id("d"), screen, 0, 0);
        engine->setCurrentDesktopForScreen(screen, 1);
        engine->windowOpened(id("e"), screen, 0, 0);
    }
}

QStringList named(std::initializer_list<const char*> names, int index)
{
    QStringList out;
    for (const char* name : names) {
        out.append(QStringLiteral("app|%1%2").arg(QString::fromLatin1(name)).arg(index));
    }
    return out;
}

} // namespace

class TestScrollEngineScreenRename : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        AX_GUARD_SUITE();
    }

    void renames_data()
    {
        QTest::addColumn<QString>("oldId");
        QTest::addColumn<QString>("newId");
        QTest::addColumn<bool>("virtualScreens");
        QTest::newRow("bare to qualified") << kBare << kQualified << false;
        QTest::newRow("qualified to bare") << kQualified << kBare << false;
        QTest::newRow("bare to qualified, virtual screens") << kBare << kQualified << true;
        QTest::newRow("qualified to bare, virtual screens") << kQualified << kBare << true;
    }

    // A baseline, not a test of the fix: the windows' screen-change path does
    // not rebuild the strips of the desktops that the output does not show.
    // Without the rename, the next set push reads the old id as a removed
    // screen and the new id as an added one. The shown strip is released,
    // and the strips of the other desktops stay under the old id.
    void withoutTheRenameTheStripsStayUnderTheOldId()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kBare});
        stage(engine, {kBare});
        QSignalSpy released(engine, &PhosphorEngine::PlacementEngineBase::windowsReleased);

        engine->setActiveScreens({kQualified});

        QCOMPARE(released.size(), 1);
        QVERIFY(windowsOn(engine, kQualified, 2).isEmpty());
        QVERIFY(windowsOn(engine, kQualified, 3).isEmpty());
    }

    // With the rename first, every strip of the output keeps its windows, its
    // order and its widths under the new id, on every desktop. The set push
    // that follows is no change.
    void renames()
    {
        QFETCH(QString, oldId);
        QFETCH(QString, newId);
        QFETCH(bool, virtualScreens);
        const QStringList oldScreens = virtualScreens ? QStringList{vs(oldId, 0), vs(oldId, 1)} : QStringList{oldId};
        const QStringList newScreens = virtualScreens ? QStringList{vs(newId, 0), vs(newId, 1)} : QStringList{newId};
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, QSet<QString>(oldScreens.cbegin(), oldScreens.cend()));
        stage(engine, oldScreens);
        engine->setCurrentDesktopForScreen(oldScreens.first(), 2);
        const int widened = Ax::mainLen(engine->lastManagedRect(named({"b"}, 0).first()));
        QVERIFY(widened != Ax::mainLen(engine->lastManagedRect(named({"a"}, 0).first())));
        // Each screen shows desktop 3 on its own. The global desktop stays 1.
        for (const QString& screen : oldScreens) {
            engine->setCurrentDesktopForScreen(screen, 3);
        }
        QSignalSpy released(engine, &PhosphorEngine::PlacementEngineBase::windowsReleased);
        QSignalSpy screens(engine, &ScrollEngine::scrollingScreensChanged);

        PhosphorScrollEngine::renameScreen(*engine, oldId, newId);
        engine->setActiveScreens(QSet<QString>(newScreens.cbegin(), newScreens.cend()));

        QCOMPARE(released.size(), 0);
        // The rename announces the set under the new id, as a set change and
        // not a desktop switch. A later push of the same set can only repeat it.
        QVERIFY(!screens.isEmpty());
        QCOMPARE(screens.first().at(1).toBool(), false);
        QStringList announced = screens.first().first().toStringList();
        announced.sort();
        QCOMPARE(announced, newScreens);
        // The desktop that each screen shows moved with it.
        for (qsizetype i = 0; i < newScreens.size(); ++i) {
            QCOMPARE(engine->managedWindowOrder(newScreens.at(i)), named({"d"}, int(i)));
        }
        for (qsizetype i = 0; i < newScreens.size(); ++i) {
            const QString& screen = newScreens.at(i);
            QCOMPARE(windowsOn(engine, screen, 1), named({"e"}, int(i)));
            QCOMPARE(windowsOn(engine, screen, 3), named({"d"}, int(i)));
            QCOMPARE(windowsOn(engine, screen, 2), named({"a", "b", "c"}, int(i)));
            engine->retile(screen);
            QCOMPARE(Ax::mainLen(engine->lastManagedRect(named({"b"}, int(i)).first())), widened);
            QCOMPARE(engine->screenForTrackedWindow(named({"a"}, int(i)).first()), screen);
            const auto* state = engine->stateForScreen(screen);
            QVERIFY(state);
            QCOMPARE(state->screenId(), screen);
        }
        for (const QString& screen : oldScreens) {
            QVERIFY(windowsOn(engine, screen, 2).isEmpty());
        }
    }

    // A strip stashed when its screen left scrolling is the structure that a
    // return to scrolling rebuilds. It follows the output, with the rule
    // overrides of its context.
    void stashAndOverridesFollowTheOutput()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kBare});
        engine->setCurrentDesktopForScreen(kBare, 2);
        engine->windowOpened(QStringLiteral("app|a"), kBare, 0, 0);
        engine->windowOpened(QStringLiteral("app|b"), kBare, 0, 0);
        engine->windowFocused(QStringLiteral("app|b"), kBare);
        engine->adjustColumnWidth(10.0, kBare);
        const int widened = Ax::mainLen(engine->lastManagedRect(QStringLiteral("app|b")));
        QVERIFY(widened != Ax::mainLen(engine->lastManagedRect(QStringLiteral("app|a"))));
        const QVariantMap overrides{{QStringLiteral("probe"), 2}};
        engine->applyPerScreenConfig(kBare, overrides);
        // An override from a time when the output had the new id before.
        engine->setCurrentDesktopForScreen(kQualified, 2);
        engine->applyPerScreenConfig(kQualified, QVariantMap{{QStringLiteral("probe"), 1}});
        engine->setActiveScreens({});

        PhosphorScrollEngine::renameScreen(*engine, kBare, kQualified);

        engine->setCurrentDesktopForScreen(kQualified, 2);
        QCOMPARE(engine->perScreenOverrides(kQualified), overrides);
        engine->setActiveScreens({kQualified});
        engine->windowOpened(QStringLiteral("app|a"), kQualified, 0, 0);
        engine->windowOpened(QStringLiteral("app|b"), kQualified, 0, 0);
        QCOMPARE(engine->managedWindowOrder(kQualified),
                 (QStringList{QStringLiteral("app|a"), QStringLiteral("app|b")}));
        QCOMPARE(Ax::mainLen(engine->lastManagedRect(QStringLiteral("app|b"))), widened);
    }

    // An own-workspace hold names the context that its window goes back to.
    void ownWorkspaceHoldFollowsTheOutput()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kBare});
        QJsonObject hold;
        hold[QLatin1String("id")] = QStringLiteral("app|away");
        hold[QLatin1String("screen")] = vs(kBare, 1);
        hold[QLatin1String("desktop")] = 2;
        hold[QLatin1String("activity")] = QString();
        engine->restoreOwnWorkspaceHold(QStringLiteral("app|away"), hold);
        QJsonObject expected = engine->ownWorkspaceHoldJson(QStringLiteral("app|away"));
        expected[QLatin1String("screen")] = vs(kQualified, 1);

        PhosphorScrollEngine::renameScreen(*engine, kBare, kQualified);

        QCOMPARE(engine->ownWorkspaceHoldJson(QStringLiteral("app|away")), expected);
    }

    // A parked strip that the output took back before it scrolls again waits
    // for its granted tiles while it still owes another window. It moves with
    // the output, so the granted tiles that arrive under the new id get their
    // old order back.
    void returnedParkedStripFollowsTheOutput()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kBare});
        const QStringList ids = named({"a", "b", "c"}, 0);
        for (const QString& id : ids) {
            engine->windowOpened(id, kBare, 0, 0);
        }
        QCoreApplication::processEvents();
        QCOMPARE(engine->managedWindowOrder(kBare), ids);
        engine->parkOutput(kBare);
        engine->pruneStatesForRemovedScreen(kBare);
        // a and c come back before the screen scrolls again. b is still owed.
        for (const QString& id : {ids.at(0), ids.at(2)}) {
            QVERIFY(engine->readoptParked(id, kBare, kBare));
            QVERIFY(!engine->isWindowTracked(id));
        }

        PhosphorScrollEngine::renameScreen(*engine, kBare, kQualified);
        engine->setActiveScreens({kQualified});
        QCoreApplication::processEvents();
        for (const QString& id : {ids.at(2), ids.at(0)}) {
            engine->windowOpened(id, kQualified, 0, 0);
        }
        QCoreApplication::processEvents();

        QCOMPARE(engine->managedWindowOrder(kQualified), (QStringList{ids.at(0), ids.at(2)}));
    }

    // An output whose id only starts with the old id is another output.
    void anotherOutputThatSharesThePrefixStays()
    {
        QObject owner;
        ScrollEngine* engine = makeProviderEngine(&owner, {kBare, kPrefixSibling});
        stage(engine, {kBare, kPrefixSibling});
        QSignalSpy released(engine, &PhosphorEngine::PlacementEngineBase::windowsReleased);

        PhosphorScrollEngine::renameScreen(*engine, kBare, kQualified);
        engine->setActiveScreens({kQualified, kPrefixSibling});

        QCOMPARE(released.size(), 0);
        QCOMPARE(windowsOn(engine, kPrefixSibling, 2), named({"a", "b", "c"}, 1));
        QCOMPARE(windowsOn(engine, kQualified, 2), named({"a", "b", "c"}, 0));
        QCOMPARE(engine->screenForTrackedWindow(named({"a"}, 1).first()), kPrefixSibling);
    }
};

QTEST_GUILESS_MAIN(TestScrollEngineScreenRename)
#include "test_scrollengine_screenrename.moc"
