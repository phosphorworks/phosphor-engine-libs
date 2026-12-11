// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_placement_order.cpp
 * @brief PlacementOrder, the staged priority order of one placement mode.
 *
 * The order owns what the user staged on a Priority page until Save. These
 * cases pin how it resolves the items, stages a move and a reset, reads as
 * dirty, discards, and settles on the verdict of a Save, against a real
 * Settings store.
 */

#include <QSignalSpy>
#include <QTest>

#include "placementsettingsnamespace.h"
#include "helpers/IsolatedConfigGuard.h"
#include "pages/placementorder.h"

#include <PhosphorEngineRuntime/Settings.h>

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

QVariantMap row(const QString& id, const QString& label, const QVariantMap& flags = {})
{
    QVariantMap map = flags;
    map.insert(QStringLiteral("id"), id);
    map.insert(QStringLiteral("displayName"), label);
    return map;
}

QStringList idsOf(const QVariantList& items)
{
    QStringList ids;
    for (const QVariant& item : items) {
        ids << item.toMap().value(QStringLiteral("id")).toString();
    }
    return ids;
}

/// Three snapping layouts, an autotile row and a scrolling template, as the
/// layout list has them.
QVariantList layoutList()
{
    return {row(QStringLiteral("c"), QStringLiteral("Columns")), row(QStringLiteral("a"), QStringLiteral("alpha")),
            row(QStringLiteral("b"), QStringLiteral("Beta")),
            row(QStringLiteral("auto"), QStringLiteral("Auto"), {{QStringLiteral("isAutotile"), true}}),
            row(QStringLiteral("t"), QStringLiteral("Template"), {{QStringLiteral("isScrollingTemplate"), true}})};
}

PlacementOrder::Candidates layouts()
{
    return [](bool) {
        return layoutList();
    };
}

} // namespace

class TestPlacementOrder : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The custom ids first, a stale id skipped, then the rest by label with
    /// no regard to case, and the id breaks a tie.
    void applyCustomOrder_putsTheCustomIdsFirst()
    {
        QHash<QString, QVariantMap> items;
        items.insert(QStringLiteral("a"), row(QStringLiteral("a"), QStringLiteral("beta")));
        items.insert(QStringLiteral("b"), row(QStringLiteral("b"), QStringLiteral("Alpha")));
        items.insert(QStringLiteral("c"), row(QStringLiteral("c"), QStringLiteral("gamma")));
        items.insert(QStringLiteral("e"), row(QStringLiteral("e"), QStringLiteral("Same")));
        items.insert(QStringLiteral("d"), row(QStringLiteral("d"), QStringLiteral("same")));
        QVariantMap named{{QStringLiteral("id"), QStringLiteral("n")},
                          {QStringLiteral("name"), QStringLiteral("delta")}};
        items.insert(QStringLiteral("n"), named);
        QCOMPARE(idsOf(applyCustomOrder({QStringLiteral("c"), QStringLiteral("gone")}, items)),
                 (QStringList{QStringLiteral("c"), QStringLiteral("b"), QStringLiteral("a"), QStringLiteral("n"),
                              QStringLiteral("d"), QStringLiteral("e")}));
    }

    /// Snapping keeps the manual layouts, scrolling keeps the templates, and
    /// tiling keeps every row. A row with no id is never kept.
    void orderItems_keepsTheRowsOfTheMode()
    {
        QVariantList list = layoutList();
        list.append(row(QString(), QStringLiteral("No id")));
        QCOMPARE(orderItems(PlacementOrder::Mode::Snapping, list).size(), 3);
        QVERIFY(!orderItems(PlacementOrder::Mode::Snapping, list).contains(QStringLiteral("auto")));
        QCOMPARE(orderItems(PlacementOrder::Mode::Scrolling, list).keys(), QStringList{QStringLiteral("t")});
        QCOMPARE(orderItems(PlacementOrder::Mode::Tiling, list).size(), 5);
    }

    /// The items follow the saved order with nothing staged. items() asks
    /// for previews, and a move does not.
    void items_followTheSavedOrder()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        settings.setSnappingLayoutOrder({QStringLiteral("b")});
        QList<bool> previewAsks;
        PlacementOrder order(settings, PlacementOrder::Mode::Snapping, [&previewAsks](bool withPreviews) {
            previewAsks << withPreviews;
            return layoutList();
        });
        QCOMPARE(idsOf(order.items()), (QStringList{QStringLiteral("b"), QStringLiteral("a"), QStringLiteral("c")}));
        QVERIFY(order.hasCustomOrder());
        QCOMPARE(order.effectiveOrder(), QStringList{QStringLiteral("b")});
        QVERIFY(!order.isDirty());
        order.move(0, 2);
        QCOMPARE(previewAsks, (QList<bool>{true, false}));
    }

    /// A move stages the whole order, announces it, and asks for the dirty
    /// mark. Moving back to the saved order reads clean. A move out of range
    /// does nothing.
    void move_stagesTheOrder()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        PlacementOrder order(settings, PlacementOrder::Mode::Snapping, layouts());
        QSignalSpy changed(&order, &PlacementOrder::orderChanged);
        QSignalSpy edited(&order, &PlacementOrder::edited);
        order.move(0, 0);
        order.move(-1, 1);
        order.move(0, 3);
        QCOMPARE(changed.count(), 0);
        QCOMPARE(edited.count(), 0);

        order.move(2, 0);
        QCOMPARE(order.effectiveOrder(), (QStringList{QStringLiteral("c"), QStringLiteral("a"), QStringLiteral("b")}));
        QCOMPARE(changed.count(), 1);
        QCOMPARE(edited.count(), 1);
        QVERIFY(order.isDirty());
        QVERIFY(settings.snappingLayoutOrder().isEmpty());

        settings.setSnappingLayoutOrder({QStringLiteral("c"), QStringLiteral("a"), QStringLiteral("b")});
        QVERIFY(!order.isDirty());
        QCOMPARE(changed.count(), 1);
    }

    /// Reset stages the default order only when the effective order is a
    /// custom one.
    void reset_stagesTheDefaultOnce()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        PlacementOrder order(settings, PlacementOrder::Mode::Tiling, layouts());
        QSignalSpy edited(&order, &PlacementOrder::edited);
        order.reset();
        QCOMPARE(edited.count(), 0);
        QVERIFY(!order.isDirty());

        settings.setTilingAlgorithmOrder({QStringLiteral("b")});
        order.reset();
        QCOMPARE(edited.count(), 1);
        QVERIFY(!order.hasCustomOrder());
        QVERIFY(order.isDirty());
        order.reset();
        QCOMPARE(edited.count(), 1);
    }

    /// Discard drops the staged order and announces it once.
    void discard_dropsTheStagedOrder()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        PlacementOrder order(settings, PlacementOrder::Mode::Scrolling, layouts());
        QSignalSpy changed(&order, &PlacementOrder::orderChanged);
        order.discard();
        QCOMPARE(changed.count(), 0);
        settings.setScrollingTemplateOrder({QStringLiteral("t")});
        QCOMPARE(changed.count(), 1);
        order.reset();
        QCOMPARE(changed.count(), 2);
        order.discard();
        QCOMPARE(changed.count(), 3);
        QVERIFY(!order.isDirty());
        QCOMPARE(order.effectiveOrder(), QStringList{QStringLiteral("t")});
    }

    /// A new saved order is announced only while nothing is staged.
    void savedOrderChange_isAnnouncedWhenNothingIsStaged()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        PlacementOrder order(settings, PlacementOrder::Mode::Snapping, layouts());
        QSignalSpy changed(&order, &PlacementOrder::orderChanged);
        settings.setSnappingLayoutOrder({QStringLiteral("a")});
        QCOMPARE(changed.count(), 1);
        order.move(0, 1);
        QCOMPARE(changed.count(), 2);
        settings.setSnappingLayoutOrder({QStringLiteral("b")});
        QCOMPARE(changed.count(), 2);
    }

    /// Save writes the staged order before the config file. Written: the
    /// staged order goes, once. Not written: Settings gets its old order
    /// back, and the staged order stays dirty.
    void save_settlesOnTheVerdict()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        settings.setSnappingLayoutOrder({QStringLiteral("a")});
        PlacementOrder order(settings, PlacementOrder::Mode::Snapping, layouts());
        QSignalSpy changed(&order, &PlacementOrder::orderChanged);
        order.move(0, 2);
        const QStringList staged = order.effectiveOrder();
        QCOMPARE(changed.count(), 1);

        order.beginSave();
        QCOMPARE(settings.snappingLayoutOrder(), staged);
        QCOMPARE(changed.count(), 1);
        order.endSave(false);
        QCOMPARE(settings.snappingLayoutOrder(), QStringList{QStringLiteral("a")});
        QCOMPARE(order.effectiveOrder(), staged);
        QVERIFY(order.isDirty());
        QCOMPARE(changed.count(), 1);

        order.beginSave();
        order.endSave(true);
        QCOMPARE(settings.snappingLayoutOrder(), staged);
        QVERIFY(!order.isDirty());
        QCOMPARE(changed.count(), 2);

        // Nothing staged: Save touches nothing and announces nothing.
        order.beginSave();
        order.endSave(true);
        order.endSave(false);
        QCOMPARE(settings.snappingLayoutOrder(), staged);
        QCOMPARE(changed.count(), 2);
    }
};

QTEST_MAIN(TestPlacementOrder)
#include "test_placement_order.moc"
