// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_rule_controller_vocabulary.cpp
 * @brief Coverage for RuleController's authoring vocabulary (the engine-mode
 *        picker tokens, the per-param input hints, the rule templates, the
 *        action-type domains, and the default payload seeding), plus the
 *        SnapToZone zone-name list helpers the editor parses and formats
 *        through.
 *
 * Split out of test_rule_controller_overview.cpp for file-size; the monitor
 * overview projections and the curve-label resolver bridge stay there, the
 * staging CRUD / dirty-tracking contract stays with TestRuleController. Like
 * both, every test here constructs its own RuleController. In a headless
 * unit run the daemon is absent, so the model starts empty and the surfaces
 * are exercised against locally-staged rules.
 */

#include <QSet>
#include <QTest>

#include "rules/ruleauthoring.h"
#include "pageids.h"
#include "rules/rulecontroller.h"
#include "rules/rulemodel.h"

#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/MatchTypes.h>
#include <PhosphorRules/RuleAction.h>

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QLatin1StringView>
#include <QList>
#include <QLocale>
#include <QScopeGuard>

using namespace PhosphorPlacementSettings;

class TestRuleControllerVocabulary : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void engineModePickerExposesAllVocabularyTokens();
    void inputHints();
    void templateCatalogueCarriesUiFields();
    void templatesProduceSeededRules_context();
    void templatesProduceSeededRules_window();
    void templatesProduceSeededRules_placement();
    void zoneNameListParsesAndFormatsRoundTrip();
    void actionTypesCarryDomain();
    void everyRegisteredActionIsListedWithItsLabel();
    void conditionVocabularyMatchesControlledEnglishNames();
    void actionVocabularyMatchesControlledEnglishNames();
    void invertedBoolActionsExposeInvertedPolarityMetadata();
    void defaultPayloadForSeedsParams();
    void modeScopedInertHintNamesActionsDecidedBeforeTheMode();
    void modeScopedInertHintJoinsInTheTranslationLanguage();
};

void TestRuleControllerVocabulary::engineModePickerExposesAllVocabularyTokens()
{
    // Pin that the SetEngineMode + DisableEngine pickers expose exactly
    // three options (snapping / autotile / scrolling) with non-empty
    // localized labels. A regression that dropped the Scrolling enum
    // option from `engineModeOptions()` or the GPL settings-layer label
    // map would surface here.
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    const QVariantList types = controller.actionTypes();
    // Each entry in `actionTypes()` carries its own `params` list (see the
    // `actionTypes()` docstring in rulecontroller.h, cited by name rather
    // than by line, which drifts). For each
    // param of kind="enum", the `options` list contains `{value, label}`
    // pairs. We walk to the `mode` param of each action and extract its
    // options to verify the closed engine-mode vocabulary.
    const auto findModeOptions = [&](const QString& typeWire) -> QVariantList {
        for (const QVariant& t : types) {
            const QVariantMap tm = t.toMap();
            if (tm.value(QStringLiteral("value")).toString() != typeWire) {
                continue;
            }
            for (const QVariant& p : tm.value(QStringLiteral("params")).toList()) {
                const QVariantMap pm = p.toMap();
                if (pm.value(QStringLiteral("key")).toString() == QLatin1String("mode")) {
                    return pm.value(QStringLiteral("options")).toList();
                }
            }
        }
        return {};
    };
    for (const QString& actionWire : {QStringLiteral("setEngineMode"), QStringLiteral("disableEngine")}) {
        const QVariantList options = findModeOptions(actionWire);
        // QVERIFY2 with the action name rather than a bare QCOMPARE: the
        // failure aborts the slot either way, so this buys the report, not
        // the second iteration. Without the message neither the line nor
        // the count says WHICH action was short.
        QVERIFY2(options.size() == 3,
                 qPrintable(QStringLiteral("%1 exposes %2 mode options").arg(actionWire).arg(options.size())));
        QStringList wireValues;
        for (const QVariant& opt : options) {
            const QVariantMap om = opt.toMap();
            wireValues.append(om.value(QStringLiteral("value")).toString());
            QVERIFY2(!om.value(QStringLiteral("label")).toString().isEmpty(),
                     qPrintable(QStringLiteral("empty label for %1 / %2")
                                    .arg(actionWire, om.value(QStringLiteral("value")).toString())));
        }
        QVERIFY2(wireValues.contains(QStringLiteral("snapping")), qPrintable(wireValues.join(QLatin1Char(','))));
        QVERIFY2(wireValues.contains(QStringLiteral("autotile")), qPrintable(wireValues.join(QLatin1Char(','))));
        QVERIFY2(wireValues.contains(QStringLiteral("scrolling")), qPrintable(wireValues.join(QLatin1Char(','))));
    }
}

void TestRuleControllerVocabulary::inputHints()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    // Match-condition value hints are keyed on the operator wire token: the
    // operators whose value editor is a plain text box AND whose syntax /
    // matching semantics aren't obvious carry a hint. The self-explanatory ones
    // (and the picker / spin-box operators) carry none. Pins the QML contract
    // (MatchLeafEditor calls matchValueHint(node.op) and shows the result beneath
    // the value field), so a regression that drops or widens it is caught.
    QVERIFY2(!controller.matchValueHint(QStringLiteral("regex")).isEmpty(),
             "the regex operator must carry an input hint");
    QVERIFY2(!controller.matchValueHint(QStringLiteral("appIdMatches")).isEmpty(),
             "the app-id-match operator must carry an input hint");
    QVERIFY2(controller.matchValueHint(QStringLiteral("equals")).isEmpty(),
             "equals is self-explanatory and must carry no hint");
    QVERIFY2(controller.matchValueHint(QStringLiteral("contains")).isEmpty(),
             "contains is self-explanatory and must carry no hint");
    QVERIFY2(controller.matchValueHint(QString()).isEmpty(), "an empty operator token yields no hint");

    // The SnapToZone action's `zones` param carries an input hint (its free-text
    // ordinal-list syntax isn't discoverable from the field). The hint rides on
    // the param descriptor in actionTypes(), and ActionRow reads `param.hint`.
    const QVariantList actions = controller.actionTypes();
    bool sawSnapToZoneZones = false;
    bool sawSnapToZoneNames = false;
    for (const QVariant& a : actions) {
        const QVariantMap action = a.toMap();
        if (action.value(QStringLiteral("value")).toString() != QLatin1String("snapToZone")) {
            continue;
        }
        for (const QVariant& p : action.value(QStringLiteral("params")).toList()) {
            const QVariantMap param = p.toMap();
            const QString key = param.value(QStringLiteral("key")).toString();
            if (key == QLatin1String("zones")) {
                sawSnapToZoneZones = true;
                QCOMPARE(param.value(QStringLiteral("kind")).toString(), QStringLiteral("zoneOrdinals"));
                QVERIFY2(!param.value(QStringLiteral("hint")).toString().isEmpty(),
                         "SnapToZone's zones param must carry an input hint");
            } else if (key == QLatin1String("zoneNames")) {
                // The zone-name twin (discussion #924) is free text too, so it
                // carries its own hint and its own kind for the editor dispatch.
                sawSnapToZoneNames = true;
                QCOMPARE(param.value(QStringLiteral("kind")).toString(), QStringLiteral("zoneNames"));
                QVERIFY2(!param.value(QStringLiteral("hint")).toString().isEmpty(),
                         "SnapToZone's zoneNames param must carry an input hint");
            }
        }
    }
    QVERIFY2(sawSnapToZoneZones, "actionTypes() must expose the SnapToZone zones param");
    QVERIFY2(sawSnapToZoneNames, "actionTypes() must expose the SnapToZone zoneNames param");
}

void TestRuleControllerVocabulary::templateCatalogueCarriesUiFields()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    // The catalog surfaced to the AddRuleWizard. Every template entry
    // must carry the three UI fields the QML grid binds against. A missing
    // field would render a tile with a blank label.
    const QVariantList templates = controller.ruleTemplates();
    QVERIFY(!templates.isEmpty());
    for (const QVariant& v : templates) {
        const QVariantMap t = v.toMap();
        // QVERIFY2 with the id so a failing entry names ITSELF. A bare
        // QVERIFY here reported only a line number, and the abort hid any
        // further bad entries behind the first.
        const QByteArray id = t.value(QStringLiteral("id")).toString().toUtf8();
        QVERIFY2(!t.value(QStringLiteral("id")).toString().isEmpty(), "template with empty id");
        QVERIFY2(!t.value(QStringLiteral("label")).toString().isEmpty(), id.constData());
        QVERIFY2(!t.value(QStringLiteral("description")).toString().isEmpty(), id.constData());
        // Every cataloged id must actually materialize. `newRuleFromTemplate`
        // returns an empty map for an unknown id, so a tile added to the
        // catalog without its matching branch below would render, be
        // clickable, and hand the sheet nothing.
        QVERIFY2(!controller.newRuleFromTemplate(t.value(QStringLiteral("id")).toString()).isEmpty(), id.constData());
        // A tile with no name renders as a blank row in the Rules page once
        // the rule is saved.
        QVERIFY2(!controller.newRuleFromTemplate(t.value(QStringLiteral("id")).toString())
                      .value(QStringLiteral("name"))
                      .toString()
                      .isEmpty(),
                 id.constData());
    }

    // The reverse direction: a `newRuleFromTemplate` branch left behind by the
    // cull, with no tile to reach it, is dead code nothing else would catch.
    // Checked by pinning the count. The loop above proves catalog → branch,
    // so an equal count proves the two sets match.
    QCOMPARE(templates.size(), 8);

    // The five templates the cull removed must not materialize. Without this a
    // resurrected branch would be reachable by anything that still remembers
    // the old id (a stored rule draft, a stale QML binding).
    for (const QString& retired :
         {QStringLiteral("lockLayoutOnMonitor"), QStringLiteral("portraitLayout"), QStringLiteral("noZoneRestoreApp"),
          QStringLiteral("undecorateApp"), QStringLiteral("excludeSmallFromAnimations")}) {
        QVERIFY2(controller.newRuleFromTemplate(retired).isEmpty(), qPrintable(retired));
    }
}

// The context-domain templates (monitor / desktop / orientation keyed):
// each seeds the match leaf and action shape the rule editor's contract
// expects. Split per family so the first failing template hides only its
// own siblings, not the whole catalog.
void TestRuleControllerVocabulary::templatesProduceSeededRules_context()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    // `layoutOnMonitor` mirrors the old MonitorStatePage assignment flow:
    // ScreenId leaf + SetEngineMode("snapping") + SetSnappingLayout (empty
    // layoutId, which the user fills in the editor). The seeded action shape
    // is the rule editor's contract; regression there silently breaks the
    // quick-start flow.
    const QVariantMap layoutRule = controller.newRuleFromTemplate(QStringLiteral("layoutOnMonitor"));
    QVERIFY(!layoutRule.value(QStringLiteral("id")).toString().isEmpty());
    QCOMPARE(layoutRule.value(QStringLiteral("match")).toMap().value(QStringLiteral("field")).toString(),
             QStringLiteral("screenId"));
    const QVariantList layoutActions = layoutRule.value(QStringLiteral("actions")).toList();
    QCOMPARE(layoutActions.size(), 2);
    QCOMPARE(layoutActions.at(0).toMap().value(QStringLiteral("type")).toString(), QStringLiteral("setEngineMode"));
    QCOMPARE(layoutActions.at(0).toMap().value(QStringLiteral("mode")).toString(), QStringLiteral("snapping"));
    QCOMPARE(layoutActions.at(1).toMap().value(QStringLiteral("type")).toString(), QStringLiteral("setSnappingLayout"));

    // `algorithmOnMonitor` is the autotile mirror: same screen leaf,
    // SetEngineMode("autotile") + SetTilingAlgorithm.
    const QVariantMap algoRule = controller.newRuleFromTemplate(QStringLiteral("algorithmOnMonitor"));
    const QVariantList algoActions = algoRule.value(QStringLiteral("actions")).toList();
    QCOMPARE(algoActions.size(), 2);
    QCOMPARE(algoActions.at(0).toMap().value(QStringLiteral("mode")).toString(), QStringLiteral("autotile"));
    QCOMPARE(algoActions.at(1).toMap().value(QStringLiteral("type")).toString(), QStringLiteral("setTilingAlgorithm"));

    // `layoutOnDesktop` is the desktop twin of layoutOnMonitor: a
    // `VirtualDesktop == 1` leaf (0 is the all-desktops sentinel, so the seed
    // must be a real desktop number) + the same SetEngineMode("snapping") +
    // SetSnappingLayout pair.
    const QVariantMap desktopRule = controller.newRuleFromTemplate(QStringLiteral("layoutOnDesktop"));
    const QVariantMap desktopMatch = desktopRule.value(QStringLiteral("match")).toMap();
    QCOMPARE(desktopMatch.value(QStringLiteral("field")).toString(), QStringLiteral("virtualDesktop"));
    QCOMPARE(desktopMatch.value(QStringLiteral("value")).toInt(), 1);
    const QVariantList desktopActions = desktopRule.value(QStringLiteral("actions")).toList();
    QCOMPARE(desktopActions.size(), 2);
    QCOMPARE(desktopActions.at(0).toMap().value(QStringLiteral("mode")).toString(), QStringLiteral("snapping"));
    QCOMPARE(desktopActions.at(1).toMap().value(QStringLiteral("type")).toString(),
             QStringLiteral("setSnappingLayout"));

    // `scrollingOnMonitor` is mode-only on purpose: ScreenId leaf +
    // SetEngineMode("scrolling") and nothing else, so the quick-start is
    // immediately savable without forcing a scrolling template choice.
    const QVariantMap scrollRule = controller.newRuleFromTemplate(QStringLiteral("scrollingOnMonitor"));
    QCOMPARE(scrollRule.value(QStringLiteral("match")).toMap().value(QStringLiteral("field")).toString(),
             QStringLiteral("screenId"));
    const QVariantList scrollActions = scrollRule.value(QStringLiteral("actions")).toList();
    QCOMPARE(scrollActions.size(), 1);
    QCOMPARE(scrollActions.at(0).toMap().value(QStringLiteral("mode")).toString(), QStringLiteral("scrolling"));
}

// The window-domain templates (per-app exclusion and float).
void TestRuleControllerVocabulary::templatesProduceSeededRules_window()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    // `excludeApp` is the per-app exclusion template (Application subject +
    // ExcludePlacement action, placement-only, as the template's title and
    // description promise, so decorations and animations stay). Single action,
    // no params required.
    const QVariantMap excludeRule = controller.newRuleFromTemplate(QStringLiteral("excludeApp"));
    QCOMPARE(excludeRule.value(QStringLiteral("match")).toMap().value(QStringLiteral("field")).toString(),
             QStringLiteral("appId"));
    const QVariantList excludeActions = excludeRule.value(QStringLiteral("actions")).toList();
    QCOMPARE(excludeActions.size(), 1);
    QCOMPARE(excludeActions.at(0).toMap().value(QStringLiteral("type")).toString(), QStringLiteral("excludePlacement"));

    // `floatApp`: AppId leaf + a single param-less Float action.
    const QVariantMap floatRule = controller.newRuleFromTemplate(QStringLiteral("floatApp"));
    QCOMPARE(floatRule.value(QStringLiteral("match")).toMap().value(QStringLiteral("field")).toString(),
             QStringLiteral("appId"));
    const QVariantList floatActions = floatRule.value(QStringLiteral("actions")).toList();
    QCOMPARE(floatActions.size(), 1);
    QCOMPARE(floatActions.at(0).toMap().value(QStringLiteral("type")).toString(), QStringLiteral("float"));
}

// The per-app placement templates (SnapToZone, RouteToScreen) and the
// unknown-id contract.
void TestRuleControllerVocabulary::templatesProduceSeededRules_placement()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    // `snapAppToZone` is the flagship per-app placement rule: AppId leaf +
    // SnapToZone seeded with ordinal 1. The template deliberately seeds an
    // ordinal rather than a name (ordinals need no layout to exist), and the
    // seed must survive the round-trip so the action has a target.
    const QVariantMap snapRule = controller.newRuleFromTemplate(QStringLiteral("snapAppToZone"));
    QCOMPARE(snapRule.value(QStringLiteral("match")).toMap().value(QStringLiteral("field")).toString(),
             QStringLiteral("appId"));
    const QVariantList snapActions = snapRule.value(QStringLiteral("actions")).toList();
    QCOMPARE(snapActions.size(), 1);
    QCOMPARE(snapActions.at(0).toMap().value(QStringLiteral("type")).toString(), QStringLiteral("snapToZone"));
    const QVariantList seededZones = snapActions.at(0).toMap().value(QStringLiteral("zones")).toList();
    QCOMPARE(seededZones.size(), 1);
    QCOMPARE(seededZones.at(0).toInt(), 1);
    QVERIFY2(!snapActions.at(0).toMap().contains(QStringLiteral("zoneNames")),
             "the template seeds ordinals only; names are the user's to add");

    // `routeAppToScreen`: AppId leaf + RouteToScreen with an empty target
    // (the user picks the monitor in the editor).
    const QVariantMap routeRule = controller.newRuleFromTemplate(QStringLiteral("routeAppToScreen"));
    QCOMPARE(routeRule.value(QStringLiteral("match")).toMap().value(QStringLiteral("field")).toString(),
             QStringLiteral("appId"));
    const QVariantList routeActions = routeRule.value(QStringLiteral("actions")).toList();
    QCOMPARE(routeActions.size(), 1);
    QCOMPARE(routeActions.at(0).toMap().value(QStringLiteral("type")).toString(), QStringLiteral("routeToScreen"));

    // An unknown id must return an empty map. The AddRuleWizard would
    // otherwise commit a UUID-less rule on a typo in the template id.
    const QVariantMap bogus = controller.newRuleFromTemplate(QStringLiteral("nonexistentTemplate"));
    QVERIFY(bogus.isEmpty());
}

void TestRuleControllerVocabulary::actionTypesCarryDomain()
{
    // The action row keys off this field to flag context-domain actions when
    // the match references window-property leaves. A regression that drops
    // the domain would silently lose the warning for the silently-never-fires
    // combination.
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    const QVariantList actions = controller.actionTypes();
    QVERIFY(!actions.isEmpty());
    QHash<QString, QString> domainOf;
    for (const QVariant& v : actions) {
        const QVariantMap m = v.toMap();
        const QString id = m.value(QStringLiteral("value")).toString();
        const QString domain = m.value(QStringLiteral("domain")).toString();
        QVERIFY2(domain == QLatin1String("context") || domain == QLatin1String("window"),
                 qPrintable(QStringLiteral("action %1 has unexpected domain %2").arg(id, domain)));
        domainOf.insert(id, domain);
    }
    // Spot-check the canonical pairs: the context actions and a sample of
    // window actions. A typo in the descriptor would flip these.
    QCOMPARE(domainOf.value(QStringLiteral("setEngineMode")), QStringLiteral("context"));
    QCOMPARE(domainOf.value(QStringLiteral("setSnappingLayout")), QStringLiteral("context"));
    QCOMPARE(domainOf.value(QStringLiteral("setTilingAlgorithm")), QStringLiteral("context"));
    QCOMPARE(domainOf.value(QStringLiteral("disableEngine")), QStringLiteral("context"));
    QCOMPARE(domainOf.value(QStringLiteral("lockContext")), QStringLiteral("context"));
    QCOMPARE(domainOf.value(QStringLiteral("float")), QStringLiteral("window"));
    QCOMPARE(domainOf.value(QStringLiteral("exclude")), QStringLiteral("window"));
    // The scoped exclusion siblings. These rows are the REAL domain guard,
    // because the generic loop above is unfalsifiable by construction (the
    // controller's two-way enum map can only ever produce "context" or
    // "window"). And `domainOf.value()` returns an empty string for an
    // absent key, so each row also pins that the action is surfaced by
    // actionTypes() at all.
    QCOMPARE(domainOf.value(QStringLiteral("excludePlacement")), QStringLiteral("window"));
    QCOMPARE(domainOf.value(QStringLiteral("excludeDecorations")), QStringLiteral("window"));
}

/// The rule editor's action picker lists every action that the process
/// registered and the user can author, each with a label and a description of
/// its own, not the wire string. Whoever registers the vocabulary, a new
/// action without a label shows up here.
void TestRuleControllerVocabulary::everyRegisteredActionIsListedWithItsLabel()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    const QVariantList actions = controller.actionTypes();
    QSet<QString> listed;
    for (const QVariant& v : actions) {
        const QVariantMap m = v.toMap();
        const QString type = m.value(QStringLiteral("value")).toString();
        listed.insert(type);
        const QString label = m.value(QStringLiteral("label")).toString();
        QVERIFY2(!label.isEmpty() && label != type, qPrintable(QStringLiteral("action %1 has no label").arg(type)));
        QVERIFY2(!m.value(QStringLiteral("description")).toString().isEmpty(),
                 qPrintable(QStringLiteral("action %1 has no description").arg(type)));
    }
    const PhosphorRules::ActionRegistry& registry = PhosphorRules::ActionRegistry::instance();
    const QStringList types = registry.registeredTypes();
    QVERIFY(!types.isEmpty());
    for (const QString& type : types) {
        if (!registry.descriptor(type)->userAuthorable) {
            continue;
        }
#ifdef PLACEMENT_TEST_HOST_NO_WORKSPACES
        if (type == QLatin1String("routeToWorkspace")) {
            QVERIFY2(!listed.contains(type), "a host without dynamic workspaces lists the workspace route");
            continue;
        }
#endif
        QVERIFY2(listed.contains(type), qPrintable(QStringLiteral("action %1 is not listed").arg(type)));
    }
}

void TestRuleControllerVocabulary::defaultPayloadForSeedsParams()
{
    // The QML action row uses `defaultPayloadFor` when the user switches the
    // type picker to a new action. A stale regression that returned a bare
    // `{type: X}` map would leave SpinBoxes anchored at 0 and `canSave`
    // would gate the rule on params the user never had a chance to fill.
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    // Float carries no params, so the payload is exactly `{type: float}`.
    const QVariantMap floatPayload = controller.defaultPayloadFor(QStringLiteral("float"));
    QCOMPARE(floatPayload.value(QStringLiteral("type")).toString(), QStringLiteral("float"));
    QCOMPARE(floatPayload.size(), 1);

    // The scoped exclusions share Float's param-less shape. The type picker
    // can now land on either, and neither had ever been driven through this
    // path before they shipped.
    for (const QString& wire : {QStringLiteral("excludePlacement"), QStringLiteral("excludeDecorations")}) {
        const QVariantMap payload = controller.defaultPayloadFor(wire);
        QCOMPARE(payload.value(QStringLiteral("type")).toString(), wire);
        QCOMPARE(payload.size(), 1);
    }

    // SetOpacity stores `display * scale`. The descriptor declares
    // defaultDisplay=100 with scale=0.01, so the seeded wire value is
    // 1.0 (100%, no visible change). A future change to the descriptor's
    // defaultDisplay would automatically flow through here. The earlier
    // seed-at-`min`=0 behavior was a bug: a SetOpacity rule was savable
    // immediately at 0% (invisible window) before the user adjusted.
    const QVariantMap opacityPayload = controller.defaultPayloadFor(QStringLiteral("setOpacity"));
    QCOMPARE(opacityPayload.value(QStringLiteral("type")).toString(), QStringLiteral("setOpacity"));
    QVERIFY(opacityPayload.contains(QStringLiteral("value")));
    QCOMPARE(opacityPayload.value(QStringLiteral("value")).toDouble(), 1.0);

    // SetEngineMode's `mode` is an enum, seeded to the first option's wire
    // value. The engineModeOptions list begins with snapping, so the default
    // pre-selects that. Changing the order in the descriptor would
    // automatically change this default.
    const QVariantMap modePayload = controller.defaultPayloadFor(QStringLiteral("setEngineMode"));
    QCOMPARE(modePayload.value(QStringLiteral("type")).toString(), QStringLiteral("setEngineMode"));
    QCOMPARE(modePayload.value(QStringLiteral("mode")).toString(), QStringLiteral("snapping"));

    // SetSnappingLayout uses the `snappingLayout` picker kind, with no implicit
    // default (the user must pick a layout), so the seeded value is an
    // empty string. `canSave` will then explicitly surface "layout missing".
    const QVariantMap layoutPayload = controller.defaultPayloadFor(QStringLiteral("setSnappingLayout"));
    QVERIFY(layoutPayload.contains(QStringLiteral("layoutId")));
    QCOMPARE(layoutPayload.value(QStringLiteral("layoutId")).toString(), QString());

    // OverrideAnimationCurve has two picker-kind params, both empty.
    const QVariantMap curvePayload = controller.defaultPayloadFor(QStringLiteral("overrideAnimationCurve"));
    QVERIFY(curvePayload.contains(QStringLiteral("event")));
    QVERIFY(curvePayload.contains(QStringLiteral("curve")));
    QCOMPARE(curvePayload.value(QStringLiteral("event")).toString(), QString());
    QCOMPARE(curvePayload.value(QStringLiteral("curve")).toString(), QString());

    // SetBorderColorActive / SetBorderColorInactive each carry a single
    // `color`-kind param keyed `value`, seeded with the accent sentinel so a
    // fresh border-color rule follows the system accent until the user picks a
    // concrete color.
    const QVariantMap borderColorActivePayload = controller.defaultPayloadFor(QStringLiteral("setBorderColorActive"));
    QCOMPARE(borderColorActivePayload.value(QStringLiteral("type")).toString(), QStringLiteral("setBorderColorActive"));
    QCOMPARE(borderColorActivePayload.value(QStringLiteral("value")).toString(), QStringLiteral("accent"));
    const QVariantMap borderColorInactivePayload =
        controller.defaultPayloadFor(QStringLiteral("setBorderColorInactive"));
    QCOMPARE(borderColorInactivePayload.value(QStringLiteral("type")).toString(),
             QStringLiteral("setBorderColorInactive"));
    QCOMPARE(borderColorInactivePayload.value(QStringLiteral("value")).toString(), QStringLiteral("accent"));

    // LockContext's `value` is a bool with defaultDisplay=1.0, so a freshly
    // type-switched lock action seeds to `value: true`. The picker opens
    // value-on (the meaningful "lock" default). A descriptor regression that
    // dropped defaultDisplay would seed `false` here, silently authoring a
    // lock action that doesn't lock.
    const QVariantMap lockPayload = controller.defaultPayloadFor(QStringLiteral("lockContext"));
    QCOMPARE(lockPayload.value(QStringLiteral("type")).toString(), QStringLiteral("lockContext"));
    QVERIFY(lockPayload.contains(QStringLiteral("value")));
    QCOMPARE(lockPayload.value(QStringLiteral("value")).toBool(), true);

    // The bool actions added for the scrolling and unfloat parity work seed
    // DELIBERATELY ASYMMETRIC polarities: each one opens on the value a user
    // authoring that rule is actually reaching for, which is the opposite of
    // whatever its governing global setting defaults to. That asymmetry is
    // the contract (the unfloat seed is spelled out in the changelog), and it
    // is exactly the kind of thing a descriptor edit flips by accident, so
    // pin both polarities rather than a sample of one. Presence is asserted
    // before the value because QVariant().toBool() also reads false.
    struct BoolSeed
    {
        QString wire;
        bool seed;
    };
    for (const BoolSeed& s : {
             // Global snapUnfloatFallbackToZone defaults OFF, so the rule opts in.
             BoolSeed{QStringLiteral("setUnfloatFallbackToZone"), true},
             // No global counterpart. The rule exists to maximize, so it opens on.
             BoolSeed{QStringLiteral("openMaximized"), true},
             // Global focus-new-windows defaults ON, so the rule opts out.
             BoolSeed{QStringLiteral("openFocused"), false},
             BoolSeed{QStringLiteral("openFullscreen"), true},
             // The per-context scrolling toggles, each seeded against its own
             // global default.
             BoolSeed{QStringLiteral("setScrollAlwaysCenterSingleColumn"), true},
             BoolSeed{QStringLiteral("setScrollCenterShortColumns"), true},
             BoolSeed{QStringLiteral("setScrollRespectMinimumSize"), false},
             BoolSeed{QStringLiteral("setScrollCropStraddlers"), true},
             BoolSeed{QStringLiteral("setScrollFocusNewWindows"), false},
             BoolSeed{QStringLiteral("setScrollSmartGaps"), false},
             BoolSeed{QStringLiteral("setScrollFocusFollowsMouse"), true},
         }) {
        const QVariantMap payload = controller.defaultPayloadFor(s.wire);
        QCOMPARE(payload.value(QStringLiteral("type")).toString(), s.wire);
        // QVERIFY2 over QVERIFY so a failing row names itself: an abort here
        // hides every later row, and the rows differ only by wire string.
        QVERIFY2(payload.contains(QStringLiteral("value")), qPrintable(s.wire));
        QVERIFY2(payload.value(QStringLiteral("value")).toBool() == s.seed, qPrintable(s.wire));
    }

    // SnapToZone seeds ONE valid ordinal (so the fresh action has a target the
    // validator accepts) and an EMPTY name list (a valid starting shape beside
    // the ordinal, and the array the editor's guards expect to find).
    const QVariantMap snapPayload = controller.defaultPayloadFor(QStringLiteral("snapToZone"));
    QCOMPARE(snapPayload.value(QStringLiteral("type")).toString(), QStringLiteral("snapToZone"));
    QCOMPARE(snapPayload.value(QStringLiteral("zones")).toList(), QVariantList{1});
    QVERIFY(snapPayload.contains(QStringLiteral("zoneNames")));
    QVERIFY(snapPayload.value(QStringLiteral("zoneNames")).toList().isEmpty());

    // Unknown type → bare `{type: X}` map. The QML side will never call this
    // with an unknown wire (the picker only offers registered types), but
    // returning a sane shape keeps the contract total.
    const QVariantMap unknownPayload = controller.defaultPayloadFor(QStringLiteral("bogusActionType"));
    QCOMPARE(unknownPayload.value(QStringLiteral("type")).toString(), QStringLiteral("bogusActionType"));
    QCOMPARE(unknownPayload.size(), 1);
}

void TestRuleControllerVocabulary::zoneNameListParsesAndFormatsRoundTrip()
{
    // The SnapToZone "Zone names" free-text contract the editor's field and
    // picker share: `,` / `;` separated, trimmed, blank and over-long entries
    // dropped, deduplicated case-insensitively keeping the first spelling, and
    // a name containing a separator or a quote rides inside straight double
    // quotes so the formatted string parses back to the same list.
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    QCOMPARE(controller.parseZoneNameList(QStringLiteral("Editor, Terminal ;Browser")),
             (QStringList{QStringLiteral("Editor"), QStringLiteral("Terminal"), QStringLiteral("Browser")}));
    QCOMPARE(controller.parseZoneNameList(QStringLiteral("  ")), QStringList{});
    QCOMPARE(controller.parseZoneNameList(QStringLiteral(",;,")), QStringList{});
    // Case-insensitive dedupe keeps the first spelling and order.
    QCOMPARE(controller.parseZoneNameList(QStringLiteral("Editor, editor, EDITOR, Terminal")),
             (QStringList{QStringLiteral("Editor"), QStringLiteral("Terminal")}));
    // A quoted token may carry separators; a doubled quote is one literal quote.
    QCOMPARE(controller.parseZoneNameList(QStringLiteral("\"Left, Right\", Main")),
             (QStringList{QStringLiteral("Left, Right"), QStringLiteral("Main")}));
    QCOMPARE(controller.parseZoneNameList(QStringLiteral("\"Say \"\"hi\"\"\"")),
             QStringList{QStringLiteral("Say \"hi\"")});
    // Unterminated quote: the likeliest real input, because the user is
    // mid-typing in a free-text field. The parser leaves `inQuotes` true to
    // end of string, so the separators are swallowed and the remainder is one
    // token. Pinned so that behavior cannot drift silently.
    QCOMPARE(controller.parseZoneNameList(QStringLiteral("\"Left, Right")), QStringList{QStringLiteral("Left, Right")});
    // A lone quote opens an empty token, which is blank and therefore dropped.
    QCOMPARE(controller.parseZoneNameList(QStringLiteral("\"")), QStringList{});
    // Quoted whitespace is still blank after trimming, so it is dropped too.
    QCOMPARE(controller.parseZoneNameList(QStringLiteral("\" \"")), QStringList{});

    // Over the per-name bound: dropped, the rest survive.
    const QString tooLong(PhosphorEngineRules::MaxZoneNameLength + 1, QLatin1Char('a'));
    const QString atBound(PhosphorEngineRules::MaxZoneNameLength, QLatin1Char('b'));
    QCOMPARE(controller.parseZoneNameList(tooLong + QStringLiteral(", ") + atBound), QStringList{atBound});

    // Formatting quotes only what needs it, and round-trips.
    QCOMPARE(controller.formatZoneNameList({QStringLiteral("Editor"), QStringLiteral("Terminal")}),
             QStringLiteral("Editor, Terminal"));
    QCOMPARE(controller.formatZoneNameList(
                 {QStringLiteral("Left, Right"), QStringLiteral("A;B"), QStringLiteral("Say \"hi\"")}),
             QStringLiteral("\"Left, Right\", \"A;B\", \"Say \"\"hi\"\"\""));
    const QStringList awkward{QStringLiteral("Left, Right"), QStringLiteral("Plain"), QStringLiteral("Say \"hi\""),
                              QStringLiteral("A;B")};
    QCOMPARE(controller.parseZoneNameList(controller.formatZoneNameList(awkward)), awkward);
    // Blank entries are dropped on format as well.
    QCOMPARE(controller.formatZoneNameList({QStringLiteral("  "), QStringLiteral("Editor")}), QStringLiteral("Editor"));
}

void TestRuleControllerVocabulary::modeScopedInertHintNamesActionsDecidedBeforeTheMode()
{
    // RouteToScreen is decided before the placement mode is known, so in a rule
    // that checks the mode it never applies, and SnapToZone does not place a
    // window when it opens. The editor shows a non-blocking hint naming both.
    // A rule without a Mode leaf, or a Mode rule whose actions all apply once
    // the mode is known, gets no hint.
    using namespace PhosphorRules;
    using namespace PhosphorEngineRules;
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    const auto ruleWith = [](const MatchExpression& match, const QList<QLatin1StringView>& types) {
        QJsonArray actions;
        for (const QLatin1StringView type : types) {
            actions.append(QJsonObject{{QStringLiteral("type"), QString(type)}});
        }
        return QJsonObject{{QStringLiteral("match"), match.toJson()}, {QStringLiteral("actions"), actions}}
            .toVariantMap();
    };
    const MatchExpression modeMatch =
        MatchExpression::makeLeaf(PhosphorEngineRules::MatchField::Mode, Operator::Equals, QStringLiteral("snapping"));
    const MatchExpression screenMatch =
        MatchExpression::makeLeaf(Field::ScreenId, Operator::Equals, QStringLiteral("DP-1"));

    const QString hint =
        controller.modeScopedInertHint(ruleWith(modeMatch, {ActionType::RouteToScreen, ActionType::SnapToZone}));
    QVERIFY(!hint.isEmpty());
    QVERIFY2(hint.contains(RuleAuthoring::actionTypeLabel(QString(ActionType::RouteToScreen))), qPrintable(hint));
    QVERIFY2(hint.contains(RuleAuthoring::actionTypeLabel(QString(ActionType::SnapToZone))), qPrintable(hint));

    // The Mode leaf nested inside an All group still counts.
    QVERIFY(!controller
                 .modeScopedInertHint(
                     ruleWith(MatchExpression::makeAll({screenMatch, modeMatch}), {ActionType::RouteToScreen}))
                 .isEmpty());

    QCOMPARE(controller.modeScopedInertHint(ruleWith(screenMatch, {ActionType::RouteToScreen, ActionType::SnapToZone})),
             QString());
    QCOMPARE(controller.modeScopedInertHint(ruleWith(modeMatch, {ActionType::SetOsdEnabled})), QString());
}

void TestRuleControllerVocabulary::modeScopedInertHintJoinsInTheTranslationLanguage()
{
    // Two inert actions are named as one list. The list joins in the language
    // the sentence is translated into, not in the system locale's: with no
    // translation loaded the sentence is English, so a German system locale
    // must not put "und" into it.
    using namespace PhosphorRules;
    using namespace PhosphorEngineRules;
    const QLocale previous;
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    const auto restoreLocale = qScopeGuard([previous] {
        QLocale::setDefault(previous);
    });
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    QJsonArray actions;
    actions.append(QJsonObject{{QStringLiteral("type"), QString(ActionType::RouteToScreen)}});
    actions.append(QJsonObject{{QStringLiteral("type"), QString(ActionType::RouteToDesktop)}});
    const QVariantMap rule = QJsonObject{
        {QStringLiteral("match"),
         MatchExpression::makeLeaf(PhosphorEngineRules::MatchField::Mode, Operator::Equals, QStringLiteral("snapping"))
             .toJson()},
        {QStringLiteral("actions"),
         actions}}.toVariantMap();

    const QString hint = controller.modeScopedInertHint(rule);
    const QString expected = QStringLiteral("“%1” and “%2”")
                                 .arg(RuleAuthoring::actionTypeLabel(QString(ActionType::RouteToScreen)),
                                      RuleAuthoring::actionTypeLabel(QString(ActionType::RouteToDesktop)));
    QVERIFY2(hint.contains(expected), qPrintable(hint));
}

void TestRuleControllerVocabulary::conditionVocabularyMatchesControlledEnglishNames()
{
    using PhosphorRules::Field;
    namespace MatchField = PhosphorEngineRules::MatchField;

    struct ExpectedCondition
    {
        Field field;
        QLatin1StringView label;
        QLatin1StringView category;
        int categoryOrder;
        bool pickerVisible;
    };

    const QList<ExpectedCondition> expected = {
        // Location (0)
        {Field::ScreenId, QLatin1StringView("Screen"), QLatin1StringView("Location"), 0, true},
        {Field::VirtualDesktop, QLatin1StringView("Workspace"), QLatin1StringView("Location"), 0, true},
        {Field::Activity, QLatin1StringView("Activity"), QLatin1StringView("Location"), 0, true},
        {MatchField::Mode, QLatin1StringView("Mode"), QLatin1StringView("Location"), 0, true},
        {MatchField::ActiveLayout, QLatin1StringView("Layout"), QLatin1StringView("Location"), 0, true},
        {MatchField::TiledWindowCount, QLatin1StringView("Number of tiled windows"), QLatin1StringView("Location"), 0,
         true},
        {Field::ScreenOrientation, QLatin1StringView("Screen orientation"), QLatin1StringView("Location"), 0, true},
        {Field::ScreenWidth, QLatin1StringView("Screen width"), QLatin1StringView("Location"), 0, true},
        {Field::ScreenHeight, QLatin1StringView("Screen height"), QLatin1StringView("Location"), 0, true},
        {Field::ScreenAspectRatio, QLatin1StringView("Screen shape"), QLatin1StringView("Location"), 0, true},
        {Field::ColorScheme, QLatin1StringView("Dark mode"), QLatin1StringView("Location"), 0, true},
        // App (1)
        {Field::AppId, QLatin1StringView("App"), QLatin1StringView("App"), 1, true},
        {Field::WindowClass, QLatin1StringView("Window class"), QLatin1StringView("App"), 1, true},
        {Field::DesktopFile, QLatin1StringView("Desktop file"), QLatin1StringView("App"), 1, true},
        {Field::WindowRole, QLatin1StringView("Window role"), QLatin1StringView("App"), 1, false},
        {Field::Pid, QLatin1StringView("Process ID"), QLatin1StringView("App"), 1, false},
        {Field::Title, QLatin1StringView("Title"), QLatin1StringView("App"), 1, true},
        {Field::CaptionNormal, QLatin1StringView("Title without suffix"), QLatin1StringView("App"), 1, true},
        {Field::WindowTag, QLatin1StringView("Window tag"), QLatin1StringView("App"), 1, true},
        // Placement (2)
        {MatchField::IsFloating, QLatin1StringView("Floating"), QLatin1StringView("Placement"), 2, true},
        {MatchField::IsSnapped, QLatin1StringView("In a zone"), QLatin1StringView("Placement"), 2, true},
        {MatchField::IsTiled, QLatin1StringView("Tiled"), QLatin1StringView("Placement"), 2, true},
        {MatchField::Zone, QLatin1StringView("Zone"), QLatin1StringView("Placement"), 2, true},
        // Size (3)
        {Field::Width, QLatin1StringView("Width"), QLatin1StringView("Size"), 3, true},
        {Field::Height, QLatin1StringView("Height"), QLatin1StringView("Size"), 3, true},
        {Field::PositionX, QLatin1StringView("Distance from left"), QLatin1StringView("Size"), 3, true},
        {Field::PositionY, QLatin1StringView("Distance from top"), QLatin1StringView("Size"), 3, true},
        // State (4)
        {Field::IsMaximized, QLatin1StringView("Maximized"), QLatin1StringView("State"), 4, true},
        {Field::IsMinimized, QLatin1StringView("Minimized"), QLatin1StringView("State"), 4, true},
        {Field::IsFullscreen, QLatin1StringView("Fullscreen"), QLatin1StringView("State"), 4, true},
        {Field::IsFocused, QLatin1StringView("Focused"), QLatin1StringView("State"), 4, true},
        {Field::IsSticky, QLatin1StringView("On all workspaces"), QLatin1StringView("State"), 4, true},
        {Field::KeepAbove, QLatin1StringView("Above other windows"), QLatin1StringView("State"), 4, true},
        {Field::KeepBelow, QLatin1StringView("Below other windows"), QLatin1StringView("State"), 4, true},
        {Field::HasDecoration, QLatin1StringView("Title bar and border"), QLatin1StringView("State"), 4, true},
        {Field::IsResizable, QLatin1StringView("Resizable"), QLatin1StringView("State"), 4, true},
        {Field::IsMovable, QLatin1StringView("Movable"), QLatin1StringView("State"), 4, true},
        {Field::IsMaximizable, QLatin1StringView("Maximizable"), QLatin1StringView("State"), 4, true},
        // Taskbar and switcher (5)
        {Field::SkipTaskbar, QLatin1StringView("Hidden from taskbar"), QLatin1StringView("Taskbar and switcher"), 5,
         true},
        {Field::SkipPager, QLatin1StringView("Hidden from workspace pager"), QLatin1StringView("Taskbar and switcher"),
         5, true},
        {Field::SkipSwitcher, QLatin1StringView("Hidden from window switcher"),
         QLatin1StringView("Taskbar and switcher"), 5, true},
        // Type (6)
        {Field::WindowType, QLatin1StringView("Window type"), QLatin1StringView("Type"), 6, true},
        {Field::IsTransient, QLatin1StringView("Dialog or menu"), QLatin1StringView("Type"), 6, true},
        {Field::IsModal, QLatin1StringView("Modal dialog"), QLatin1StringView("Type"), 6, true},
        {Field::IsNotification, QLatin1StringView("Notification"), QLatin1StringView("Type"), 6, true},
    };

    QCOMPARE(expected.size(), PhosphorRules::allFields().size());

    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    QHash<QString, QVariantMap> byWire;
    for (const QVariant& entry : controller.matchFields()) {
        const QVariantMap map = entry.toMap();
        byWire.insert(map.value(QStringLiteral("wire")).toString(), map);
    }

    int expectedVisibleCount = 0;
    for (const ExpectedCondition& item : expected) {
        const QString wire = PhosphorRules::fieldToString(item.field);
        QVERIFY2(!wire.isEmpty(), "every condition must have a non-empty wire key");
        QCOMPARE(PhosphorRules::fieldFromString(wire), item.field);
        QCOMPARE(RuleModel::fieldLabel(item.field), QString(item.label));
        if (item.pickerVisible) {
            ++expectedVisibleCount;
            QVERIFY2(byWire.contains(wire), qPrintable(wire));
            const QVariantMap map = byWire.value(wire);
            QCOMPARE(map.value(QStringLiteral("label")).toString(), QString(item.label));
            QCOMPARE(map.value(QStringLiteral("category")).toString(), QString(item.category));
            QCOMPARE(map.value(QStringLiteral("categoryOrder")).toInt(), item.categoryOrder);
        } else {
            QVERIFY2(!byWire.contains(wire), qPrintable(wire));
        }
    }
    QCOMPARE(byWire.size(), expectedVisibleCount);
}

void TestRuleControllerVocabulary::actionVocabularyMatchesControlledEnglishNames()
{
    namespace ActionType = PhosphorEngineRules::ActionType;

    struct ExpectedAction
    {
        QLatin1StringView wire;
        QLatin1StringView label;
        QLatin1StringView category;
        int categoryOrder;
    };

    const QList<ExpectedAction> expected = {
        // Mode and layout (0)
        {ActionType::SetEngineMode, QLatin1StringView("Mode"), QLatin1StringView("Mode and layout"), 0},
        {ActionType::SetSnappingLayout, QLatin1StringView("Layout"), QLatin1StringView("Mode and layout"), 0},
        {ActionType::SetTilingAlgorithm, QLatin1StringView("Algorithm"), QLatin1StringView("Mode and layout"), 0},
        {ActionType::SetAlgorithmParam, QLatin1StringView("Algorithm parameter"), QLatin1StringView("Mode and layout"),
         0},
        {ActionType::SetScrollingTemplate, QLatin1StringView("Template"), QLatin1StringView("Mode and layout"), 0},
        {ActionType::DisableEngine, QLatin1StringView("Disable placement"), QLatin1StringView("Mode and layout"), 0},
        {ActionType::LockContext, QLatin1StringView("Lock layout"), QLatin1StringView("Mode and layout"), 0},
        {ActionType::DefaultLayoutAssignment, QLatin1StringView("Default layout"), QLatin1StringView("Mode and layout"),
         0},
        {ActionType::SetOsdEnabled, QLatin1StringView("On-screen displays"), QLatin1StringView("Mode and layout"), 0},
        {ActionType::SetDragSelectorEnabled, QLatin1StringView("Drag selector"), QLatin1StringView("Mode and layout"),
         0},
        // Tiling (1)
        {ActionType::SetMaxWindows, QLatin1StringView("Maximum windows"), QLatin1StringView("Tiling"), 1},
        {ActionType::SetSplitRatio, QLatin1StringView("Main area size"), QLatin1StringView("Tiling"), 1},
        {ActionType::SetMasterCount, QLatin1StringView("Windows in main area"), QLatin1StringView("Tiling"), 1},
        {ActionType::SetInsertPosition, QLatin1StringView("New window placement"), QLatin1StringView("Tiling"), 1},
        {ActionType::SetOverflowBehavior, QLatin1StringView("When there is no room"), QLatin1StringView("Tiling"), 1},
        {ActionType::SetDragBehavior, QLatin1StringView("Drag without key"), QLatin1StringView("Tiling"), 1},
        // Scrolling (2)
        {ActionType::SetScrollDefaultColumnWidth, QLatin1StringView("Default column width"),
         QLatin1StringView("Scrolling"), 2},
        {ActionType::SetScrollDefaultWindowHeight, QLatin1StringView("Default window height"),
         QLatin1StringView("Scrolling"), 2},
        {ActionType::SetScrollDefaultColumnDisplay, QLatin1StringView("Open new columns as"),
         QLatin1StringView("Scrolling"), 2},
        {ActionType::SetScrollInsertPosition, QLatin1StringView("New column position"), QLatin1StringView("Scrolling"),
         2},
        {ActionType::SetCenterFocusedColumn, QLatin1StringView("Center focused column"), QLatin1StringView("Scrolling"),
         2},
        {ActionType::SetScrollAlwaysCenterSingleColumn, QLatin1StringView("Center single column"),
         QLatin1StringView("Scrolling"), 2},
        {ActionType::SetScrollCenterShortColumns, QLatin1StringView("Center short columns"),
         QLatin1StringView("Scrolling"), 2},
        {ActionType::SetScrollCropStraddlers, QLatin1StringView("Crop columns at screen edge"),
         QLatin1StringView("Scrolling"), 2},
        {ActionType::SetScrollStripAxis, QLatin1StringView("Strip direction"), QLatin1StringView("Scrolling"), 2},
        {ActionType::SetScrollDropSideLinks, QLatin1StringView("Link columns when dropped side by side"),
         QLatin1StringView("Scrolling"), 2},
        {ActionType::SetScrollFocusNewWindows, QLatin1StringView("Focus new windows"), QLatin1StringView("Scrolling"),
         2},
        {ActionType::SetScrollFocusFollowsMouse, QLatin1StringView("Focus follows mouse"),
         QLatin1StringView("Scrolling"), 2},
        {ActionType::SetScrollFocusFollowsMouseMaxScroll, QLatin1StringView("Maximum scroll when focus follows mouse"),
         QLatin1StringView("Scrolling"), 2},
        {ActionType::SetScrollRespectMinimumSize, QLatin1StringView("Respect minimum window size"),
         QLatin1StringView("Scrolling"), 2},
        {ActionType::SetScrollSmartGaps, QLatin1StringView("Smart gaps"), QLatin1StringView("Scrolling"), 2},
        {ActionType::SetScrollStickyWindowHandling, QLatin1StringView("Windows on all workspaces"),
         QLatin1StringView("Scrolling"), 2},
        // Tab indicator (3)
        {ActionType::SetTabIndicatorEnabled, QLatin1StringView("Tab indicator"), QLatin1StringView("Tab indicator"), 3},
        {ActionType::SetTabIndicatorStyle, QLatin1StringView("Style"), QLatin1StringView("Tab indicator"), 3},
        {ActionType::SetTabIndicatorPosition, QLatin1StringView("Position"), QLatin1StringView("Tab indicator"), 3},
        {ActionType::SetTabIndicatorHideWhenSingleTab, QLatin1StringView("Include single-window columns"),
         QLatin1StringView("Tab indicator"), 3},
        {ActionType::SetTabIndicatorPlaceWithinColumn, QLatin1StringView("Reserve space inside column"),
         QLatin1StringView("Tab indicator"), 3},
        {ActionType::SetTabIndicatorGap, QLatin1StringView("Gap to window"), QLatin1StringView("Tab indicator"), 3},
        {ActionType::SetTabIndicatorWidth, QLatin1StringView("Thickness"), QLatin1StringView("Tab indicator"), 3},
        {ActionType::SetTabIndicatorLength, QLatin1StringView("Length"), QLatin1StringView("Tab indicator"), 3},
        {ActionType::SetTabIndicatorGapsBetweenTabs, QLatin1StringView("Gap between tabs"),
         QLatin1StringView("Tab indicator"), 3},
        {ActionType::SetTabIndicatorCornerRadius, QLatin1StringView("Tab corner radius"),
         QLatin1StringView("Tab indicator"), 3},
        {ActionType::SetTabIndicatorActiveColor, QLatin1StringView("Active tab"), QLatin1StringView("Tab indicator"),
         3},
        {ActionType::SetTabIndicatorInactiveColor, QLatin1StringView("Inactive tab"),
         QLatin1StringView("Tab indicator"), 3},
        {ActionType::SetTabIndicatorUrgentColor, QLatin1StringView("Urgent tab"), QLatin1StringView("Tab indicator"),
         3},
        {ActionType::SetTabIndicatorFontFamily, QLatin1StringView("Tab font"), QLatin1StringView("Tab indicator"), 3},
        {ActionType::SetTabIndicatorFontWeight, QLatin1StringView("Tab font weight"),
         QLatin1StringView("Tab indicator"), 3},
        {ActionType::SetTabIndicatorFontItalic, QLatin1StringView("Italic tab names"),
         QLatin1StringView("Tab indicator"), 3},
        {ActionType::SetTabIndicatorFontUnderline, QLatin1StringView("Underlined tab names"),
         QLatin1StringView("Tab indicator"), 3},
        {ActionType::SetTabIndicatorFontStrikeout, QLatin1StringView("Struck-through tab names"),
         QLatin1StringView("Tab indicator"), 3},
        // Drop indicator (4)
        {ActionType::SetDropIndicatorEnabled, QLatin1StringView("Drop indicator"), QLatin1StringView("Drop indicator"),
         4},
        {ActionType::SetDropIndicatorColor, QLatin1StringView("Indicator fill"), QLatin1StringView("Drop indicator"),
         4},
        {ActionType::SetDropIndicatorBorderColor, QLatin1StringView("Indicator border"),
         QLatin1StringView("Drop indicator"), 4},
        {ActionType::SetDropIndicatorOpacity, QLatin1StringView("Indicator opacity"),
         QLatin1StringView("Drop indicator"), 4},
        {ActionType::SetDropIndicatorBorderWidth, QLatin1StringView("Indicator border width"),
         QLatin1StringView("Drop indicator"), 4},
        {ActionType::SetDropIndicatorBorderRadius, QLatin1StringView("Indicator corner radius"),
         QLatin1StringView("Drop indicator"), 4},
        // Zones (5)
        {ActionType::OverrideOverlayShader, QLatin1StringView("Zone shader"), QLatin1StringView("Zones"), 5},
        {ActionType::OverrideOverlayStyle, QLatin1StringView("Zone style"), QLatin1StringView("Zones"), 5},
        {ActionType::SetOverlayHighlightColor, QLatin1StringView("Color under pointer"), QLatin1StringView("Zones"), 5},
        {ActionType::SetOverlayInactiveColor, QLatin1StringView("Color of other zones"), QLatin1StringView("Zones"), 5},
        {ActionType::SetOverlayBorderColor, QLatin1StringView("Zone border color"), QLatin1StringView("Zones"), 5},
        {ActionType::SetOverlayActiveOpacity, QLatin1StringView("Opacity under pointer"), QLatin1StringView("Zones"),
         5},
        {ActionType::SetOverlayInactiveOpacity, QLatin1StringView("Opacity of other zones"), QLatin1StringView("Zones"),
         5},
        {ActionType::SetOverlayBorderWidth, QLatin1StringView("Zone border width"), QLatin1StringView("Zones"), 5},
        {ActionType::SetOverlayBorderRadius, QLatin1StringView("Zone corner radius"), QLatin1StringView("Zones"), 5},
        {ActionType::SetOverlayShowZoneNumbers, QLatin1StringView("Zone numbers"), QLatin1StringView("Zones"), 5},
        // Gaps (6)
        {ActionType::SetInnerGap, QLatin1StringView("Gap between windows"), QLatin1StringView("Gaps"), 6},
        {ActionType::SetOuterGap, QLatin1StringView("Gap at screen edges"), QLatin1StringView("Gaps"), 6},
        {ActionType::SetUsePerSideOuterGap, QLatin1StringView("Custom gap for each edge"), QLatin1StringView("Gaps"),
         6},
        {ActionType::SetOuterGapTop, QLatin1StringView("Top gap"), QLatin1StringView("Gaps"), 6},
        {ActionType::SetOuterGapBottom, QLatin1StringView("Bottom gap"), QLatin1StringView("Gaps"), 6},
        {ActionType::SetOuterGapLeft, QLatin1StringView("Left gap"), QLatin1StringView("Gaps"), 6},
        {ActionType::SetOuterGapRight, QLatin1StringView("Right gap"), QLatin1StringView("Gaps"), 6},
        // Window, place (7)
        {ActionType::Float, QLatin1StringView("Float window"), QLatin1StringView("Window, place"), 7},
        {ActionType::SnapToZone, QLatin1StringView("Snap to zones"), QLatin1StringView("Window, place"), 7},
        {ActionType::KeepPlacement, QLatin1StringView("Keep window in place"), QLatin1StringView("Window, place"), 7},
        {ActionType::RouteToScreen, QLatin1StringView("Open on screen"), QLatin1StringView("Window, place"), 7},
        {ActionType::RouteToDesktop, QLatin1StringView("Open on workspace"), QLatin1StringView("Window, place"), 7},
        {ActionType::RouteToWorkspace, QLatin1StringView("Open on named workspace"), QLatin1StringView("Window, place"),
         7},
        {ActionType::RestorePosition, QLatin1StringView("Restore floating windows"), QLatin1StringView("Window, place"),
         7},
        {ActionType::SetRestoreToZoneOnLogin, QLatin1StringView("Restore placed windows"),
         QLatin1StringView("Window, place"), 7},
        {ActionType::SetRestoreSizeOnUnsnap, QLatin1StringView("Restore size when leaving a zone"),
         QLatin1StringView("Window, place"), 7},
        {ActionType::SetUnfloatFallbackToZone, QLatin1StringView("Return to zone after floating"),
         QLatin1StringView("Window, place"), 7},
        {ActionType::Exclude, QLatin1StringView("Exclude window"), QLatin1StringView("Window, place"), 7},
        {ActionType::ExcludePlacement, QLatin1StringView("Exclude from placement"), QLatin1StringView("Window, place"),
         7},
        {ActionType::ExcludeOwnWorkspace, QLatin1StringView("No dedicated workspace"),
         QLatin1StringView("Window, place"), 7},
        // Window, new column (8)
        {ActionType::OpenColumnWidth, QLatin1StringView("Column width"), QLatin1StringView("Window, new column"), 8},
        {ActionType::OpenWindowHeight, QLatin1StringView("Window height"), QLatin1StringView("Window, new column"), 8},
        {ActionType::OpenColumnPlacement, QLatin1StringView("Strip position"), QLatin1StringView("Window, new column"),
         8},
        {ActionType::OpenTabbed, QLatin1StringView("Open as tab"), QLatin1StringView("Window, new column"), 8},
        {ActionType::OpenTabGroup, QLatin1StringView("Open in tab group"), QLatin1StringView("Window, new column"), 8},
        {ActionType::OpenMaximized, QLatin1StringView("Open maximized"), QLatin1StringView("Window, new column"), 8},
        {ActionType::OpenFullscreen, QLatin1StringView("Open fullscreen"), QLatin1StringView("Window, new column"), 8},
        {ActionType::OpenFocused, QLatin1StringView("Focus window"), QLatin1StringView("Window, new column"), 8},
        // Window, look (9)
        {ActionType::SetBorderVisible, QLatin1StringView("Border"), QLatin1StringView("Window, look"), 9},
        {ActionType::SetBorderWidth, QLatin1StringView("Border width"), QLatin1StringView("Window, look"), 9},
        {ActionType::SetBorderRadius, QLatin1StringView("Corner radius"), QLatin1StringView("Window, look"), 9},
        {ActionType::SetBorderColorActive, QLatin1StringView("Focused border color"), QLatin1StringView("Window, look"),
         9},
        {ActionType::SetBorderColorInactive, QLatin1StringView("Unfocused border color"),
         QLatin1StringView("Window, look"), 9},
        {ActionType::SetHideTitleBar, QLatin1StringView("Title bar"), QLatin1StringView("Window, look"), 9},
        {ActionType::SetOpacity, QLatin1StringView("Opacity"), QLatin1StringView("Window, look"), 9},
        {ActionType::SetOpacityTintVisible, QLatin1StringView("Opacity and tint"), QLatin1StringView("Window, look"),
         9},
        {ActionType::SetTintStrength, QLatin1StringView("Tint strength"), QLatin1StringView("Window, look"), 9},
        {ActionType::SetTintColor, QLatin1StringView("Tint color"), QLatin1StringView("Window, look"), 9},
        {ActionType::OverrideDecorationChain, QLatin1StringView("Decorations"), QLatin1StringView("Window, look"), 9},
        {ActionType::ExcludeDecorations, QLatin1StringView("No decorations"), QLatin1StringView("Window, look"), 9},
        // Window, tab color (10)
        {ActionType::TabColorActive, QLatin1StringView("Active tab color"), QLatin1StringView("Window, tab color"), 10},
        {ActionType::TabColorInactive, QLatin1StringView("Inactive tab color"), QLatin1StringView("Window, tab color"),
         10},
        {ActionType::TabColorUrgent, QLatin1StringView("Urgent tab color"), QLatin1StringView("Window, tab color"), 10},
        {ActionType::DropIndicatorColor, QLatin1StringView("Drop indicator fill"),
         QLatin1StringView("Window, tab color"), 10},
        {ActionType::DropIndicatorBorderColor, QLatin1StringView("Drop indicator border"),
         QLatin1StringView("Window, tab color"), 10},
        // Window, animation (11)
        {ActionType::OverrideAnimationShader, QLatin1StringView("Effect"), QLatin1StringView("Window, animation"), 11},
        {ActionType::OverrideAnimationTiming, QLatin1StringView("Duration"), QLatin1StringView("Window, animation"),
         11},
        {ActionType::OverrideAnimationCurve, QLatin1StringView("Curve"), QLatin1StringView("Window, animation"), 11},
        {ActionType::ExcludeAnimations, QLatin1StringView("No animations"), QLatin1StringView("Window, animation"), 11},
        // Window, behavior (12)
        {ActionType::SetWindowLayer, QLatin1StringView("Above or below other windows"),
         QLatin1StringView("Window, behavior"), 12},
        {ActionType::ScrollFactor, QLatin1StringView("Scroll speed"), QLatin1StringView("Window, behavior"), 12},
    };

    const PhosphorRules::ActionRegistry& registry = PhosphorRules::ActionRegistry::instance();
    QCOMPARE(expected.size(), registry.registeredTypes().size());

    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    QHash<QString, QVariantMap> byWire;
    for (const QVariant& entry : controller.actionTypes()) {
        const QVariantMap map = entry.toMap();
        byWire.insert(map.value(QStringLiteral("value")).toString(), map);
    }

    int expectedListedCount = 0;
    for (const ExpectedAction& item : expected) {
        const QString wire(item.wire);
        QVERIFY2(registry.descriptor(wire).has_value(), qPrintable(wire));
        QCOMPARE(RuleAuthoring::actionTypeLabel(wire), QString(item.label));
        const QVariantMap seeded = controller.defaultPayloadFor(wire);
        QCOMPARE(seeded.value(QStringLiteral("type")).toString(), wire);
#ifdef PLACEMENT_TEST_HOST_NO_WORKSPACES
        if (item.wire == ActionType::RouteToWorkspace) {
            QVERIFY(!byWire.contains(wire));
            continue;
        }
#endif
        ++expectedListedCount;
        QVERIFY2(byWire.contains(wire), qPrintable(wire));
        const QVariantMap map = byWire.value(wire);
        QCOMPARE(map.value(QStringLiteral("label")).toString(), QString(item.label));
        QCOMPARE(map.value(QStringLiteral("category")).toString(), QString(item.category));
        QCOMPARE(map.value(QStringLiteral("categoryOrder")).toInt(), item.categoryOrder);
    }
    QCOMPARE(byWire.size(), expectedListedCount);
}

void TestRuleControllerVocabulary::invertedBoolActionsExposeInvertedPolarityMetadata()
{
    namespace ActionType = PhosphorEngineRules::ActionType;
    namespace ActionParam = PhosphorEngineRules::ActionParam;

    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    const QSet<QString> expectedInverted{
        QString(ActionType::SetHideTitleBar),
        QString(ActionType::SetTabIndicatorHideWhenSingleTab),
    };

    int boolActionCount = 0;
    int invertedCount = 0;
    for (const QVariant& entry : controller.actionTypes()) {
        const QVariantMap action = entry.toMap();
        const QString wire = action.value(QStringLiteral("value")).toString();
        for (const QVariant& paramVar : action.value(QStringLiteral("params")).toList()) {
            const QVariantMap param = paramVar.toMap();
            if (param.value(QStringLiteral("kind")).toString() != QLatin1String("bool")) {
                continue;
            }
            ++boolActionCount;
            const bool shouldInvert = expectedInverted.contains(wire);
            QCOMPARE(param.value(QStringLiteral("invertBool")).toBool(), shouldInvert);
            QCOMPARE(param.value(QStringLiteral("onLabel")).toString(),
                     RuleAuthoring::boolActionStateLabel(wire, !shouldInvert));
            QCOMPARE(param.value(QStringLiteral("offLabel")).toString(),
                     RuleAuthoring::boolActionStateLabel(wire, shouldInvert));
            if (shouldInvert) {
                ++invertedCount;
                QCOMPARE(param.value(QStringLiteral("key")).toString(), QString(ActionParam::Value));
                // Wire default remains `true` (hide) so rule-engine/JSON semantics stay unchanged.
                const QVariantMap seeded = controller.defaultPayloadFor(wire);
                QCOMPARE(seeded.value(QString(ActionParam::Value)).toBool(), true);
                // Positive param label and description match the positive action name and switch polarity.
                QVERIFY2(param.value(QStringLiteral("label")).toString().startsWith(QStringLiteral("Show")),
                         qPrintable(wire + QStringLiteral(": ") + param.value(QStringLiteral("label")).toString()));
                QVERIFY2(
                    action.value(QStringLiteral("description")).toString().startsWith(QStringLiteral("Shows or hides")),
                    qPrintable(wire + QStringLiteral(": ") + action.value(QStringLiteral("description")).toString()));
            }
        }
    }
    QVERIFY(boolActionCount >= 30);
    QCOMPARE(invertedCount, expectedInverted.size());

    // SetOpacityTintVisible description names its sibling rules rather than referring to itself.
    const QString opacityTintDesc = RuleAuthoring::actionDescription(QString(ActionType::SetOpacityTintVisible));
    QVERIFY(opacityTintDesc.contains(QStringLiteral("Opacity, Tint strength, and Tint color")));
}

QTEST_MAIN(TestRuleControllerVocabulary)

#include "test_rule_controller_vocabulary.moc"
