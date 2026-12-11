// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The placement match fields: their wire strings (a contract with every
// rules.json), their shape, their registration, and stored rules that name
// them, which load and write back unchanged.

#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/WindowQuery.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QTest>

using namespace PhosphorRules;
using namespace PhosphorEngineRules;
namespace CRB = PhosphorEngineRules::ContextRuleBridge;

namespace {

void unregisterAll()
{
    for (const FieldDefinition& d : placementFieldDefinitions()) {
        FieldRegistry::instance().unregisterField(d.field);
    }
}

QJsonObject leaf(const QString& field, const QString& op, const QJsonValue& value)
{
    return QJsonObject{{QStringLiteral("field"), field}, {QStringLiteral("op"), op}, {QStringLiteral("value"), value}};
}

} // namespace

class TestMatchFields : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void init()
    {
        unregisterAll();
    }

    void cleanupTestCase()
    {
        unregisterAll();
    }

    void testWireStrings()
    {
        // The wire strings are the ones that rules.json holds, from the time
        // these fields were built into phosphor-rules. Spelled out here, the
        // one place they are pinned.
        registerPlacementFields(FieldRegistry::instance());
        QCOMPARE(fieldToString(MatchField::IsFloating), QStringLiteral("isFloating"));
        QCOMPARE(fieldToString(MatchField::IsSnapped), QStringLiteral("isSnapped"));
        QCOMPARE(fieldToString(MatchField::Zone), QStringLiteral("zone"));
        QCOMPARE(fieldToString(MatchField::IsTiled), QStringLiteral("isTiled"));
        QCOMPARE(fieldToString(MatchField::Mode), QStringLiteral("mode"));
        QCOMPARE(fieldToString(MatchField::TiledWindowCount), QStringLiteral("tiledWindowCount"));
        QCOMPARE(fieldToString(MatchField::ActiveLayout), QStringLiteral("activeLayout"));
        // The wire string of the built-in field that later releases have, so
        // a rule keeps loading across the upgrade.
        QCOMPARE(fieldToString(MatchField::WindowTag), QStringLiteral("windowTag"));
    }

    void testShape()
    {
        registerPlacementFields(FieldRegistry::instance());
        QCOMPARE(FieldRegistry::instance().registeredFields().size(), 8);

        for (const Field f : {MatchField::IsFloating, MatchField::IsSnapped, MatchField::IsTiled}) {
            QVERIFY(fieldIsBool(f));
            QVERIFY(!fieldIsContext(f));
            QVERIFY(windowSourcedFields().contains(f));
        }
        QVERIFY(fieldIsString(MatchField::Zone));
        QVERIFY(windowSourcedFields().contains(MatchField::Zone));
        QVERIFY(fieldIsString(MatchField::Mode));
        QVERIFY(fieldIsContext(MatchField::Mode));
        QVERIFY(fieldIsNumeric(MatchField::TiledWindowCount));
        QVERIFY(fieldIsContext(MatchField::TiledWindowCount));
        QVERIFY(fieldIsString(MatchField::ActiveLayout));
        QVERIFY(fieldIsContext(MatchField::ActiveLayout));
        QVERIFY(fieldIsString(MatchField::WindowTag));
        QVERIFY(windowSourcedFields().contains(MatchField::WindowTag));

        // The operators of each value kind, as when the fields were built in,
        // so a stored `activeLayout startsWith "autotile:"` keeps loading.
        QVERIFY(operatorsFor(MatchField::ActiveLayout).contains(Operator::StartsWith));
        QVERIFY(operatorsFor(MatchField::TiledWindowCount).contains(Operator::GreaterThan));

        // The editor hints.
        const auto mode = FieldRegistry::instance().definition(MatchField::Mode);
        QVERIFY(mode.has_value());
        QCOMPARE(mode->kind, QString(MatchFieldKind::Mode));
        QCOMPARE(mode->enumWireValues,
                 (QStringList{QStringLiteral("snapping"), QStringLiteral("tiling"), QStringLiteral("scrolling")}));
        QCOMPARE(FieldRegistry::instance().definition(MatchField::Zone)->kind, QString(MatchFieldKind::Zone));
        QCOMPARE(FieldRegistry::instance().definition(MatchField::ActiveLayout)->kind, QString(MatchFieldKind::Layout));
    }

    void testPresenceOnAQuery()
    {
        // Mode and ActiveLayout are present on every query (empty when not
        // stamped), the count and the window fields are absent until stamped.
        registerPlacementFields(FieldRegistry::instance());
        WindowQuery q;
        QVERIFY(q.valueForField(MatchField::Mode).has_value());
        QVERIFY(q.valueForField(MatchField::Mode)->toString().isEmpty());
        QVERIFY(q.valueForField(MatchField::ActiveLayout).has_value());
        QVERIFY(!q.valueForField(MatchField::TiledWindowCount).has_value());
        for (const Field f : {MatchField::IsFloating, MatchField::IsSnapped, MatchField::Zone, MatchField::IsTiled}) {
            QVERIFY(!q.valueForField(f).has_value());
        }
        QVERIFY(!q.hasWindow());

        // A count of 0 is a real count, not an unknown one.
        q.registeredValues.insert(MatchField::TiledWindowCount, 0);
        QVERIFY(MatchExpression::makeLeaf(MatchField::TiledWindowCount, Operator::Equals, 0).evaluate(q));
        QVERIFY(!q.hasWindow());

        q.registeredValues.insert(MatchField::IsTiled, false);
        QVERIFY(q.hasWindow());
        QVERIFY(MatchExpression::makeLeaf(MatchField::IsTiled, Operator::Equals, false).evaluate(q));
    }

    void testModeTokenVocabulary()
    {
        // The MatchField::Mode vocabulary is a WIRE contract: the tokens are
        // written into saved rules and stamped onto every query by producers in
        // other libraries. Spell the three wire strings out literally here, so
        // a rename has to come through this test.
        QCOMPARE(QString(ModeToken::Snapping), QStringLiteral("snapping"));
        QCOMPARE(QString(ModeToken::Tiling), QStringLiteral("tiling"));
        QCOMPARE(QString(ModeToken::Scrolling), QStringLiteral("scrolling"));
        QCOMPARE(static_cast<int>(sizeof(kModeTokens) / sizeof(kModeTokens[0])), 3);
        QCOMPARE(QString(kModeTokens[0]), QString(ModeToken::Snapping));
        QCOMPARE(QString(kModeTokens[1]), QString(ModeToken::Tiling));
        QCOMPARE(QString(kModeTokens[2]), QString(ModeToken::Scrolling));

        // The trap this vocabulary exists to prevent: the engine-mode ACTION
        // vocabulary spells the middle value "autotile". A Mode match leaf
        // carrying that token silently never matches, so the two must stay
        // distinct.
        for (const QLatin1StringView token : kModeTokens) {
            QVERIFY2(QString(token) != QStringLiteral("autotile"), token.data());
        }
    }

    void testStoredMatchLoadsAndRoundTrips()
    {
        // A match that names every placement field, as rules.json holds it.
        const QJsonObject json{
            {QStringLiteral("all"),
             QJsonArray{
                 leaf(QStringLiteral("mode"), QStringLiteral("equals"), QStringLiteral("tiling")),
                 leaf(QStringLiteral("tiledWindowCount"), QStringLiteral("greaterThan"), 1),
                 leaf(QStringLiteral("activeLayout"), QStringLiteral("startsWith"), QStringLiteral("autotile:")),
                 leaf(QStringLiteral("isFloating"), QStringLiteral("equals"), false),
                 leaf(QStringLiteral("isSnapped"), QStringLiteral("equals"), false),
                 leaf(QStringLiteral("isTiled"), QStringLiteral("equals"), true),
                 QJsonObject{{QStringLiteral("none"),
                              QJsonArray{leaf(QStringLiteral("zone"), QStringLiteral("equals"),
                                              QStringLiteral("{a1b2c3d4-0000-0000-0000-000000000001}"))}}},
             }},
        };

        // Not registered: the leaves are kept, never match, and write back.
        const auto opaque = MatchExpression::fromJson(json);
        QVERIFY(opaque.has_value());
        QVERIFY(opaque->hasOpaqueLeaf());
        QCOMPARE(opaque->toJson(), json);
        // The context bridge does not take it for a plain context assignment.
        QVERIFY(CRB::pinsNonDimensionContextField(*opaque));

        // Registered: real leaves, which evaluate.
        registerPlacementFields(FieldRegistry::instance());
        const auto expr = MatchExpression::fromJson(json);
        QVERIFY(expr.has_value());
        QVERIFY(!expr->hasOpaqueLeaf());
        QCOMPARE(expr->toJson(), json);

        WindowQuery q;
        q.appId = QStringLiteral("a");
        q.registeredValues.insert(MatchField::Mode, QString(ModeToken::Tiling));
        q.registeredValues.insert(MatchField::TiledWindowCount, 2);
        q.registeredValues.insert(MatchField::ActiveLayout, QStringLiteral("autotile:bsp"));
        q.registeredValues.insert(MatchField::IsFloating, false);
        q.registeredValues.insert(MatchField::IsSnapped, false);
        q.registeredValues.insert(MatchField::IsTiled, true);
        QVERIFY(expr->evaluate(q));
        q.registeredValues.insert(MatchField::Zone, QStringLiteral("{a1b2c3d4-0000-0000-0000-000000000001}"));
        QVERIFY(!expr->evaluate(q));
    }

    void testNonDimensionContextFieldsIncludeRegisteredOnes()
    {
        registerPlacementFields(FieldRegistry::instance());
        const auto screen = MatchExpression::makeLeaf(Field::ScreenId, Operator::Equals, QStringLiteral("DP-1"));
        QVERIFY(!CRB::pinsNonDimensionContextField(MatchExpression::makeAll({screen})));
        for (const Field f : {MatchField::Mode, MatchField::ActiveLayout}) {
            const auto m =
                MatchExpression::makeAll({screen, MatchExpression::makeLeaf(f, Operator::Equals, QStringLiteral("x"))});
            QVERIFY(CRB::pinsNonDimensionContextField(m));
        }
        QVERIFY(CRB::pinsNonDimensionContextField(MatchExpression::makeAll(
            {screen, MatchExpression::makeLeaf(MatchField::TiledWindowCount, Operator::GreaterThan, 1)})));
        // A window field is not a context pin.
        QVERIFY(!CRB::pinsNonDimensionContextField(MatchExpression::makeAll(
            {screen, MatchExpression::makeLeaf(MatchField::IsTiled, Operator::Equals, true)})));
    }
};

QTEST_GUILESS_MAIN(TestMatchFields)
#include "test_matchfields.moc"
