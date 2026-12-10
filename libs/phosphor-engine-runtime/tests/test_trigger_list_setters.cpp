// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// isWholeTriggerList, the check every trigger-list setter of SettingsService
// runs before it stores a value. The store canonicalizes a trigger list on
// write and drops what it cannot use, so a setter that let such a list
// through stored less than was sent while it answered true.

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>

#include <QStringList>
#include <QTest>

using namespace PhosphorEngineRuntime;

namespace {
QVariantMap trigger(int modifier, int mouseButton)
{
    return {{QStringLiteral("modifier"), modifier}, {QStringLiteral("mouseButton"), mouseButton}};
}
} // namespace

class TestTriggerListSetters : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void wellFormedList_isAccepted()
    {
        const QVariant v = QVariantList{trigger(0, 8), trigger(4, 0)};
        QVERIFY(isWholeTriggerList(v, &canonicalTriggerList));
        QVERIFY(isWholeTriggerList(v, &canonicalWheelTriggerList));
    }

    // Clearing a binding is a real choice, not a dropped list.
    void emptyList_isAccepted()
    {
        QVERIFY(isWholeTriggerList(QVariantList{}, &canonicalTriggerList));
        QVERIFY(isWholeTriggerList(QVariantList{}, &canonicalWheelTriggerList));
    }

    // toList() of these is an empty list, which would clear the binding.
    void nonList_isRefused()
    {
        QVERIFY(!isWholeTriggerList(5, &canonicalTriggerList));
        QVERIFY(!isWholeTriggerList(trigger(0, 8), &canonicalTriggerList));
        QVERIFY(!isWholeTriggerList(QStringList{QStringLiteral("Meta")}, &canonicalTriggerList));
        QVERIFY(!isWholeTriggerList(QVariant(), &canonicalTriggerList));
    }

    // One bad entry refuses the whole list, so a valid neighbor is not
    // stored alone.
    void malformedEntry_isRefused()
    {
        const QVariantMap noFields{{QStringLiteral("key"), QStringLiteral("Meta")}};
        QVERIFY(!isWholeTriggerList(QVariantList{trigger(0, 8), noFields}, &canonicalTriggerList));
        QVERIFY(!isWholeTriggerList(QVariantList{trigger(0, 8), 3}, &canonicalTriggerList));
        QVERIFY(!isWholeTriggerList(QVariantList{trigger(0, -1)}, &canonicalTriggerList));
    }

    // A wheel entry with neither half claims nothing, and the wheel lists
    // drop it. The drag lists keep it.
    void emptyWheelEntry_isRefusedOnWheelLists()
    {
        const QVariant v = QVariantList{trigger(0, 0)};
        QVERIFY(!isWholeTriggerList(v, &canonicalWheelTriggerList));
        QVERIFY(isWholeTriggerList(v, &canonicalTriggerList));
    }

    // Past the cap the store keeps only the first entries.
    void overCap_isRefused()
    {
        QVariantList v;
        for (int i = 0; i <= ConfigDefaults::maxTriggersPerAction(); ++i) {
            v.append(trigger(0, 1));
        }
        QVERIFY(!isWholeTriggerList(v, &canonicalTriggerList));
        v.removeLast();
        QVERIFY(isWholeTriggerList(v, &canonicalTriggerList));
    }
};

QTEST_GUILESS_MAIN(TestTriggerListSetters)
#include "test_trigger_list_setters.moc"
