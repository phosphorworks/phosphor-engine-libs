// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_rule_controller.cpp
 * @brief Coverage for RuleController, the staging controller behind
 *        the unified Rules page.
 *
 * The controller supports both direct RuleStore persistence and an
 * asynchronous placement IPC / daemon-callback path. In a headless unit run
 * without a store or IPC client, `daemonReachable` is false and the model
 * starts empty. This file pins the staging contract, authoring metadata,
 * user-rule staging gate, zone list providers, renumber/conflict/repush
 * machinery, direct RuleStore persistence, and placement IPC integration.
 */

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <algorithm>
#include <memory>

#include "pageids.h"
#include "rules/ruleauthoring.h"
#include "rules/rulecontroller.h"
#include "rules/rulemodel.h"
#include "utils/placementipcclient.h"

#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorIpc/IpcCallContext.h>
#include <PhosphorIpc/IpcRouter.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleSet.h>
#include <PhosphorRules/RuleStore.h>

using namespace PhosphorPlacementSettings;
using namespace PhosphorRules;
using namespace PhosphorEngineRules;

class TestRuleController : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void newEmptyRuleShapesBySubject();
    void addUpdateRemoveByUuid();
    void dirtyTrackingAndRevert();
    void userAuthorableFilterHidesInternalActions();
    void moveRuleReorders();
    void flatPriorityIgnoresBandsOnReorder();
    void authoringMetadata();
    void operatorMetadata();
    void actionMetadata();
    void boolActionPolaritySweep();
    void matchIsContextOnlyClassifies();
    void validationIssuesForJsonFlags();
    void asyncCommitAndRevertAreInvokable();
    void discardOfACleanPageSucceedsWithoutThePlacementService();
    void stageUserRulesEnforcesTheAddRuleBoundary();
    void stageUserRulesRaisesTheCommitGate();
    void stageUserRulesMatchingSavedLeavesClean();
    void defaultPriorityForRuleMatchesAddRuleFromJson();
    void promotedLeafRootRoundTrips();
    void zoneListProvidersPublishOnlyOnChange();
    void draftRuleFollowsItsDesktopThroughARenumber();
    void daemonRemapAfterARenumberIsNoConflict();
    void daemonRemapBeforeTheRenumberClearsTheConflict();
    void foreignWriteAfterARenumberStillConflicts();
    void liveWorkspacesHoldTheWindowRulesOfADraft();
    void windowRulesMoveWhenTheDaemonDoesNotHoldThem();
    void unreadableDaemonReplyKeepsTheConflict();
    void cleanPageTakesTheDaemonsMovedRules();
    void renumberDuringASaveSavesTheMovedRules();
    void renumberDuringTheSecondPushFailsTheSave();
    void failedSecondPushKeepsThePageDirty();
    void renumberDuringAFailedSecondPushKeepsThePageDirty();
    void saveWithNoRenumberLeavesThePageClean();
    void rejectedSaveAfterTheDaemonsMoveComparesTheSets();
    void failedSaveAfterTheDaemonsMoveComparesTheSets();
    void renumberAsksTheDaemonOnlyWhenARuleNamesADesktop();
    void failedFetchOnADirtyPageRaisesTheConflict();
    void storeBacked_commitsDirectlyWithThreeWayMergeAndZeroWireCalls();
    void storeBacked_reloadAndRevertDoNotDoubleLoad();
    void storeBacked_brokenFileRefusesEachSave();
    void storeBacked_saveWaitsForTheConversion();
    void storeBacked_refusedSaveKeepsTheRulesOfAnotherProcess_data();
    void storeBacked_refusedSaveKeepsTheRulesOfAnotherProcess();
    void storeBacked_repairedFileWithOtherRulesWarns();
    void storeBacked_repairedFileWithKnownRulesIsOverwritten();
    void ipcBacked_listsReactsToChangesAndReconnects();
    void invalidDraft_emitOnChangeAndSignalOrdering();
    void invalidDraft_asyncCommitErrorReporting();
    void invalidDraft_discardAndRevertClearAndFailedRevertPreserves();
    void invalidDraft_externalReloadRaisesDaemonChangedWhileDirty();
    void invalidDraft_removeRuleNormalizedUuidAndNonMatching();
    void invalidDraft_stageUserRulesClearsInvalidDraft();
    void invalidDraft_midFlightOnPushReplyPreservesDirtyAndInvalidDraft();
    void invalidDraft_updateRuleFromJsonClearsWithoutDirtyDip();
    void invalidDraft_updateRuleFromJsonRestoresCleanWhenRevertedToSaved();
};

void TestRuleController::newEmptyRuleShapesBySubject()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    const QVariantMap monitor = controller.newEmptyRule(QStringLiteral("monitor"));
    QVERIFY(!monitor.value(QStringLiteral("id")).toString().isEmpty());
    QVERIFY(monitor.contains(QStringLiteral("match")));
    // The monitor subject starts with a ScreenId leaf.
    const QVariantMap monitorMatch = monitor.value(QStringLiteral("match")).toMap();
    QCOMPARE(monitorMatch.value(QStringLiteral("field")).toString(), QStringLiteral("screenId"));

    const QVariantMap app = controller.newEmptyRule(QStringLiteral("application"));
    const QVariantMap appMatch = app.value(QStringLiteral("match")).toMap();
    QCOMPARE(appMatch.value(QStringLiteral("field")).toString(), QStringLiteral("appId"));

    const QVariantMap activity = controller.newEmptyRule(QStringLiteral("activity"));
    const QVariantMap activityMatch = activity.value(QStringLiteral("match")).toMap();
    QCOMPARE(activityMatch.value(QStringLiteral("field")).toString(), QStringLiteral("activity"));

    // The desktop subject starts with a VirtualDesktop leaf, seeded at 1
    // because 0 is the "unpinned" sentinel and would match nothing.
    const QVariantMap desktop = controller.newEmptyRule(QStringLiteral("desktop"));
    const QVariantMap desktopMatch = desktop.value(QStringLiteral("match")).toMap();
    QCOMPARE(desktopMatch.value(QStringLiteral("field")).toString(), QStringLiteral("virtualDesktop"));
    QCOMPARE(desktopMatch.value(QStringLiteral("value")).toInt(), 1);

    // Animation and Custom both start from the catch-all All{} composite.
    // They are the two subjects that do NOT seed a bare leaf. Because their
    // match shapes are identical, the PRIORITY is the only thing separating
    // the two branches, so a dispatch that routed one into the other would be
    // invisible without asserting it.
    const QVariantMap custom = controller.newEmptyRule(QStringLiteral("custom"));
    QVERIFY(custom.value(QStringLiteral("match")).toMap().contains(QStringLiteral("all")));
    const QVariantMap animation = controller.newEmptyRule(QStringLiteral("animation"));
    QVERIFY(animation.value(QStringLiteral("match")).toMap().contains(QStringLiteral("all")));
    QVERIFY2(custom.value(QStringLiteral("priority")).toInt() != animation.value(QStringLiteral("priority")).toInt(),
             "custom and animation must not collapse onto one band");

    // Every subject the New Rule dialog offers is covered above. An id it does
    // not know falls through to the custom shape rather than producing an
    // empty map, so a typo in the QML catalog degrades rather than breaks.
    const QVariantMap unknown = controller.newEmptyRule(QStringLiteral("no-such-subject"));
    QVERIFY(!unknown.value(QStringLiteral("id")).toString().isEmpty());
    QVERIFY(unknown.value(QStringLiteral("match")).toMap().contains(QStringLiteral("all")));

    // Each fresh rule carries a distinct UUID.
    QVERIFY(monitor.value(QStringLiteral("id")).toString() != app.value(QStringLiteral("id")).toString());
}

void TestRuleController::addUpdateRemoveByUuid()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    // Build an application rule, give it a usable action, and add it.
    QVariantMap rule = controller.newEmptyRule(QStringLiteral("application"));
    rule[QStringLiteral("actions")] = QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("float")}}};
    const QString id = controller.addRuleFromJson(rule);
    QVERIFY(!id.isEmpty());
    QCOMPARE(controller.model()->rowCount(), 1);

    // Update by UUID: rename it.
    QVariantMap fetched = controller.ruleJson(id);
    QCOMPARE(fetched.value(QStringLiteral("id")).toString(), id);
    fetched[QStringLiteral("name")] = QStringLiteral("Renamed");
    QVERIFY(controller.updateRuleFromJson(fetched));
    QCOMPARE(controller.ruleJson(id).value(QStringLiteral("name")).toString(), QStringLiteral("Renamed"));

    // setRuleEnabled toggles the flag.
    QVERIFY(controller.setRuleEnabled(id, false));
    QCOMPARE(controller.ruleJson(id).value(QStringLiteral("enabled")).toBool(), false);

    // Remove by UUID.
    QVERIFY(controller.removeRule(id));
    QCOMPARE(controller.model()->rowCount(), 0);
    QVERIFY(!controller.removeRule(id));

    // The negative half of the by-UUID surface. Every one of these takes an id
    // from QML, where a stale binding or a deleted-then-clicked row hands over
    // an id the model no longer has. They must refuse, not assert or write.
    const QString ghost = QUuid::createUuid().toString();
    QVERIFY2(controller.ruleJson(ghost).isEmpty(), "ruleJson must return an empty map for an unknown id");
    QVERIFY2(!controller.setRuleEnabled(ghost, true), "setRuleEnabled must refuse an unknown id");
    QVERIFY2(!controller.removeRule(ghost), "removeRule must refuse an unknown id");

    QVariantMap orphan = controller.newEmptyRule(QStringLiteral("application"));
    orphan[QStringLiteral("id")] = ghost;
    orphan[QStringLiteral("actions")] = QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("float")}}};
    QVERIFY2(!controller.updateRuleFromJson(orphan), "updateRuleFromJson must refuse an id the model does not hold");
    QCOMPARE(controller.model()->rowCount(), 0);
}

void TestRuleController::dirtyTrackingAndRevert()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    QVERIFY(!controller.isDirty());

    QSignalSpy dirtySpy(&controller, &RuleController::dirtyChanged);

    QVariantMap rule = controller.newEmptyRule(QStringLiteral("application"));
    rule[QStringLiteral("actions")] = QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("float")}}};
    const QString id = controller.addRuleFromJson(rule);
    QVERIFY(!id.isEmpty());

    // Adding a rule flips the dirty bit, exactly once. A floor (>= 1) would
    // pass for an add that emitted dirtyChanged three times, which is the
    // regression this signal is most likely to grow. CLAUDE.md's "only emit
    // when the value actually changes" applies here.
    QVERIFY(controller.isDirty());
    QCOMPARE(dirtySpy.count(), 1);

    // Without a store or IPC client, revert() fails asynchronously and leaves
    // the staged edit intact so unsaved changes are never dropped silently.
    QSignalSpy revertSpy(&controller, &RuleController::revertFinished);
    QSignalSpy loadedSpy(&controller, &RuleController::rulesLoaded);
    controller.revert();
    QTRY_COMPARE(revertSpy.count(), 1);
    QCOMPARE(revertSpy.first().first().toBool(), false);
    QCOMPARE(loadedSpy.count(), 0);
    QVERIFY(controller.isDirty());
}

void TestRuleController::userAuthorableFilterHidesInternalActions()
{
    // Pin that the controller's actionTypes() picker honors the
    // `userAuthorable=false` flag on ActionDescriptor. Without this test the
    // filter is dead code, because every shipped descriptor currently defaults to
    // userAuthorable=true, so a regression that bypasses the filter (e.g.
    // re-introducing a hand-maintained allow-list) would slip through CI.
    //
    // Register a sentinel descriptor flagged as non-authorable, walk the
    // picker, then restore the descriptor to its prior state so the rest
    // of the test suite isn't disturbed.
    using PhosphorRules::ActionDescriptor;
    using PhosphorRules::ActionDomain;
    using PhosphorRules::ActionRegistry;

    static const QString kSentinelType = QStringLiteral("test-sentinel-internal-action");
    auto& registry = ActionRegistry::instance();
    const bool prevExists = registry.isRegistered(kSentinelType);
    const std::optional<ActionDescriptor> prev = registry.descriptor(kSentinelType);

    // RAII cleanup: restore the prior descriptor (or unregister the sentinel
    // entirely) even if an assertion throws / fails mid-test. Without this,
    // a QVERIFY2 failure between the two registerAction calls would skip
    // the trailing cleanup and leak the sentinel into the registry for the
    // remainder of the test binary's lifetime.
    struct RegistryGuard
    {
        ActionRegistry& registry;
        QString type;
        bool prevExists;
        std::optional<ActionDescriptor> prev;
        ~RegistryGuard()
        {
            if (prevExists && prev.has_value()) {
                registry.registerAction(*prev);
            } else {
                registry.unregisterAction(type);
            }
        }
    };
    RegistryGuard guard{registry, kSentinelType, prevExists, prev};

    ActionDescriptor sentinel;
    sentinel.type = kSentinelType;
    sentinel.slotFor = [](const QJsonObject&) {
        return QStringLiteral("test-sentinel-slot");
    };
    sentinel.validate = [](const QJsonObject&) {
        return true;
    };
    sentinel.terminal = false;
    sentinel.domain = ActionDomain::Window;
    sentinel.userAuthorable = false;
    registry.registerAction(sentinel);

    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    const QVariantList types = controller.actionTypes();
    bool found = false;
    for (const QVariant& t : types) {
        const QVariantMap tm = t.toMap();
        if (tm.value(QStringLiteral("value")).toString() == kSentinelType) {
            found = true;
            break;
        }
    }
    QVERIFY2(!found, "actionTypes() must exclude descriptors with userAuthorable=false");

    // Now flip the descriptor to userAuthorable=true and confirm the same
    // sentinel surfaces. The filter is the only thing keeping it hidden.
    sentinel.userAuthorable = true;
    registry.registerAction(sentinel);
    const QVariantList typesAuthorable = controller.actionTypes();
    bool foundAuthorable = false;
    for (const QVariant& t : typesAuthorable) {
        const QVariantMap tm = t.toMap();
        if (tm.value(QStringLiteral("value")).toString() == kSentinelType) {
            foundAuthorable = true;
            break;
        }
    }
    QVERIFY2(foundAuthorable, "actionTypes() must include descriptors with userAuthorable=true");
    // RegistryGuard's dtor handles cleanup.
}

void TestRuleController::moveRuleReorders()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    auto makeApp = [&](const QString& appId) {
        QVariantMap rule = controller.newEmptyRule(QStringLiteral("application"));
        QVariantMap match = rule.value(QStringLiteral("match")).toMap();
        match[QStringLiteral("value")] = appId;
        rule[QStringLiteral("match")] = match;
        rule[QStringLiteral("actions")] = QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("float")}}};
        return controller.addRuleFromJson(rule);
    };

    const QString a = makeApp(QStringLiteral("a"));
    const QString b = makeApp(QStringLiteral("b"));
    const QString c = makeApp(QStringLiteral("c"));
    QVERIFY(!a.isEmpty() && !b.isEmpty() && !c.isEmpty());

    // Moving C above A is a pure list-order reorder, renormalized so list order
    // maps onto priority order: the list becomes C, A, B.
    QVERIFY(controller.moveRule(c, a));
    RuleModel* model = controller.model();
    QCOMPARE(model->index(0, 0).data(RuleModel::IdRole).toString(), c);
    QCOMPARE(model->index(1, 0).data(RuleModel::IdRole).toString(), a);
    QCOMPARE(model->index(2, 0).data(RuleModel::IdRole).toString(), b);

    // Earlier list index maps to higher (global) priority.
    const int prioFirst = model->index(0, 0).data(RuleModel::PriorityRole).toInt();
    const int prioLast = model->index(2, 0).data(RuleModel::PriorityRole).toInt();
    QVERIFY(prioFirst > prioLast);
}

void TestRuleController::flatPriorityIgnoresBandsOnReorder()
{
    // Priority is one flat global sequence. Section "bands" only seed a new
    // rule's default position, they do NOT cap precedence. A cross-band drag
    // must let a lower-band rule outrank a higher-band one.
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    // Application rule (float action → Applications band) and a Monitor rule
    // (context match + lockContext → Context band, which seeds higher).
    QVariantMap appRule = controller.newEmptyRule(QStringLiteral("application"));
    {
        QVariantMap match = appRule.value(QStringLiteral("match")).toMap();
        match[QStringLiteral("value")] = QStringLiteral("firefox");
        appRule[QStringLiteral("match")] = match;
        appRule[QStringLiteral("actions")] =
            QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("float")}}};
    }
    const QString appId = controller.addRuleFromJson(appRule);
    QVERIFY(!appId.isEmpty());

    QVariantMap monRule = controller.newEmptyRule(QStringLiteral("monitor"));
    {
        QVariantMap match = monRule.value(QStringLiteral("match")).toMap();
        match[QStringLiteral("value")] = QStringLiteral("DP-1");
        monRule[QStringLiteral("match")] = match;
        monRule[QStringLiteral("actions")] = QVariantList{
            QVariantMap{{QStringLiteral("type"), QStringLiteral("lockContext")}, {QStringLiteral("value"), true}}};
    }
    const QString monId = controller.addRuleFromJson(monRule);
    QVERIFY(!monId.isEmpty());

    RuleModel* model = controller.model();
    const auto rowOf = [&](const QString& id) {
        for (int i = 0; i < model->rowCount(); ++i)
            if (model->index(i, 0).data(RuleModel::IdRole).toString() == id)
                return i;
        return -1;
    };
    const auto prioOf = [&](const QString& id) {
        return model->index(rowOf(id), 0).data(RuleModel::PriorityRole).toInt();
    };

    // Band-seeded insert: the Monitor rule (higher band) seeds ABOVE the
    // Application rule even though it was added second.
    QVERIFY(rowOf(monId) < rowOf(appId));
    QVERIFY(prioOf(monId) > prioOf(appId));

    // Cross-band drag: drop the Application rule above the Monitor rule. Position
    // now decides. The Application rule outranks the Monitor rule despite its
    // lower band. (The old banded scheme would have snapped it back below.)
    QVERIFY(controller.moveRule(appId, monId));
    QVERIFY(rowOf(appId) < rowOf(monId));
    QVERIFY(prioOf(appId) > prioOf(monId));
}

void TestRuleController::authoringMetadata()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    const QVariantList fields = controller.matchFields();
    QVERIFY(!fields.isEmpty());
    // Every field entry carries value / label / valueKind, and the kind is one
    // the QML leaf editor dispatches on. The picker kinds drive dedicated
    // editors, so each is asserted present below (zone through the
    // kindByWire check further down), catching a regression that reverts a
    // field to `string` and silently drops its picker.
    bool sawScreenKind = false;
    bool sawActivityKind = false;
    bool sawWindowTypeKind = false;
    bool sawModeKind = false;
    bool sawOrientationKind = false;
    bool sawLayoutKind = false;
    bool sawVirtualDesktopKind = false;
    bool sawColorSchemeKind = false;
    bool sawAspectRatioKind = false;
    for (const QVariant& v : fields) {
        const QVariantMap f = v.toMap();
        QVERIFY(f.contains(QStringLiteral("value")));
        QVERIFY(!f.value(QStringLiteral("label")).toString().isEmpty());
        const QString kind = f.value(QStringLiteral("valueKind")).toString();
        QVERIFY(kind == QLatin1String("string") || kind == QLatin1String("number") || kind == QLatin1String("bool")
                || kind == QLatin1String("screen") || kind == QLatin1String("activity")
                || kind == QLatin1String("windowType") || kind == QLatin1String("virtualDesktop")
                || kind == QLatin1String("mode") || kind == QLatin1String("orientation")
                || kind == QLatin1String("layout") || kind == QLatin1String("colorScheme")
                || kind == QLatin1String("aspectRatio") || kind == QLatin1String("zone"));
        if (kind == QLatin1String("screen")) {
            sawScreenKind = true;
        }
        if (kind == QLatin1String("activity")) {
            sawActivityKind = true;
        }
        if (kind == QLatin1String("layout")) {
            sawLayoutKind = true;
        }
        if (kind == QLatin1String("virtualDesktop")) {
            sawVirtualDesktopKind = true;
        }
        // Closed-vocab dropdown fields must carry an `options` array of {value, wire,
        // label} triples so the editor can render the dropdown. ScreenOrientation
        // (orientation) is one of these (it mirrors mode), so it is validated here
        // too, guarding against a regression that reverts it to a bare string field.
        // ColorScheme (light/dark) is the third of the same shape: without it in
        // this loop a dropped options array would leave the editor's dropdown
        // empty with nothing failing.
        // ScreenAspectRatio (aspectRatio) is the fourth string-token dropdown
        // and is held to the same shape.
        if (kind == QLatin1String("windowType") || kind == QLatin1String("mode") || kind == QLatin1String("orientation")
            || kind == QLatin1String("colorScheme") || kind == QLatin1String("aspectRatio")) {
            if (kind == QLatin1String("windowType")) {
                sawWindowTypeKind = true;
            } else if (kind == QLatin1String("mode")) {
                sawModeKind = true;
            } else if (kind == QLatin1String("orientation")) {
                sawOrientationKind = true;
            } else if (kind == QLatin1String("aspectRatio")) {
                sawAspectRatioKind = true;
            } else {
                sawColorSchemeKind = true;
            }
            const QVariantList options = f.value(QStringLiteral("options")).toList();
            QVERIFY2(!options.isEmpty(), "enum valueKind must expose options for the dropdown");
            for (const QVariant& opt : options) {
                const QVariantMap m = opt.toMap();
                QVERIFY(m.contains(QStringLiteral("value")));
                QVERIFY(m.contains(QStringLiteral("wire")));
                QVERIFY(!m.value(QStringLiteral("label")).toString().isEmpty());
            }
        }
    }
    QVERIFY(sawScreenKind);
    QVERIFY(sawActivityKind);
    QVERIFY(sawWindowTypeKind);
    QVERIFY(sawModeKind);
    // The two match fields this expansion adds must keep their editor-driving kinds:
    // ScreenOrientation → "orientation" dropdown, ActiveLayout → "layout" picker. A
    // regression reverting either to "string" would silently break the editor.
    QVERIFY(sawOrientationKind);
    QVERIFY(sawLayoutKind);
    // VirtualDesktop keeps its dedicated "virtualDesktop" kind, which drives the
    // desktop-name picker in the editor and the name resolution in the summaries.
    QVERIFY(sawVirtualDesktopKind);
    // ColorScheme keeps its own "colorScheme" kind. Reverting it to a bare
    // string field would drop the light/dark dropdown and leave the user
    // hand-typing the token, so the kind is pinned the same way the others are.
    QVERIFY(sawColorSchemeKind);
    QVERIFY(sawAspectRatioKind);

    // Picker categories drive the fly-out submenu grouping. Every field carries
    // a non-empty category label + a categoryOrder int. The Field enum
    // interleaves state/context, so assert grouping is by CATEGORY (via the
    // language-independent order), not by enum position. The formerly single
    // State bucket is split into fine-grained categories:
    // Alphabetical by label: Context=0, Identity=1, Placement=2, Size=3,
    // State=4, Taskbar & switcher=5, Type=6.
    QHash<QString, int> fieldCategoryOrder;
    QHash<QString, QString> fieldCategoryLabel;
    for (const QVariant& v : fields) {
        const QVariantMap f = v.toMap();
        QVERIFY(!f.value(QStringLiteral("category")).toString().isEmpty());
        QVERIFY(f.contains(QStringLiteral("categoryOrder")));
        // Every field carries one-line help (the leaf editor's info-icon
        // tooltip). A missing description would render the icon mute again.
        QVERIFY2(
            !f.value(QStringLiteral("description")).toString().isEmpty(),
            qPrintable(QStringLiteral("field %1 has no description").arg(f.value(QStringLiteral("wire")).toString())));
        fieldCategoryOrder.insert(f.value(QStringLiteral("wire")).toString(),
                                  f.value(QStringLiteral("categoryOrder")).toInt());
        fieldCategoryLabel.insert(f.value(QStringLiteral("wire")).toString(),
                                  f.value(QStringLiteral("category")).toString());
    }
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("appId"), -1), 1); // Identity
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("windowType"), -1), 6); // Type
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("isTransient"), -1), 6); // Type
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("isFullscreen"), -1), 4); // State
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("isMaximized"), -1), 4); // State
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("skipTaskbar"), -1), 5); // Taskbar & switcher
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("skipSwitcher"), -1), 5); // Taskbar & switcher
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("isFloating"), -1), 2); // Placement
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("isSnapped"), -1), 2); // Placement
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("isTiled"), -1), 2); // Placement
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("zone"), -1), 2); // Placement
    // Snapped and Zone are snapping-mode fields: the heading names all three
    // modes' placement state, not the tiling engine alone.
    QCOMPARE(fieldCategoryLabel.value(QStringLiteral("zone")), QStringLiteral("Placement"));
    QCOMPARE(fieldCategoryLabel.value(QStringLiteral("isSnapped")), QStringLiteral("Placement"));
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("width"), -1), 3); // Size
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("height"), -1), 3); // Size
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("screenId"), -1), 0); // Context
    // ColorScheme is a context field, not a window-state one: it resolves per
    // screen/desktop/activity like screenId, so it belongs in the Context
    // bucket. A descriptor that dropped it into State would bury it under the
    // window properties in the fly-out.
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("colorScheme"), -1), 0); // Context
    // The screen-shape fields describe the monitor, so they sit with the
    // other Context fields rather than with the window Size fields.
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("screenWidth"), -1), 0); // Context
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("screenHeight"), -1), 0); // Context
    QCOMPARE(fieldCategoryOrder.value(QStringLiteral("screenAspectRatio"), -1), 0); // Context

    // The four match conditions (IsTransient/IsNotification/Width/Height) must be
    // authorable: present in the picker with the correct value kind, and with
    // the operators their category implies (bool -> Equals only; numeric ->
    // Equals/GreaterThan/LessThan). Guards the category-driven editor wiring
    // against a future deny-set or classifier regression.
    QHash<QString, QString> kindByWire;
    QHash<QString, int> valueByWire;
    for (const QVariant& v : fields) {
        const QVariantMap f = v.toMap();
        const QString wire = f.value(QStringLiteral("wire")).toString();
        kindByWire.insert(wire, f.value(QStringLiteral("valueKind")).toString());
        valueByWire.insert(wire, f.value(QStringLiteral("value")).toInt());
    }
    QCOMPARE(kindByWire.value(QStringLiteral("isTransient")), QStringLiteral("bool"));
    QCOMPARE(kindByWire.value(QStringLiteral("isNotification")), QStringLiteral("bool"));
    QCOMPARE(kindByWire.value(QStringLiteral("width")), QStringLiteral("number"));
    QCOMPARE(kindByWire.value(QStringLiteral("height")), QStringLiteral("number"));
    // The screen-size context fields: width and height take the numeric editor,
    // the aspect ratio its own dropdown, whose options are exactly the rules
    // library's ratio vocabulary so the picker cannot offer a token nothing stamps.
    QCOMPARE(kindByWire.value(QStringLiteral("screenWidth")), QStringLiteral("number"));
    QCOMPARE(kindByWire.value(QStringLiteral("screenHeight")), QStringLiteral("number"));
    QCOMPARE(kindByWire.value(QStringLiteral("screenAspectRatio")), QStringLiteral("aspectRatio"));
    for (const QVariant& v : fields) {
        const QVariantMap f = v.toMap();
        if (f.value(QStringLiteral("wire")).toString() != QLatin1String("screenAspectRatio")) {
            continue;
        }
        const QVariantList options = f.value(QStringLiteral("options")).toList();
        QCOMPARE(options.size(), static_cast<int>(std::size(PhosphorRules::kAspectRatioTokens)));
        QCOMPARE(options.first().toMap().value(QStringLiteral("wire")).toString(),
                 QString(PhosphorRules::kAspectRatioTokens[0].token));
    }
    QCOMPARE(controller.operatorsForField(valueByWire.value(QStringLiteral("screenAspectRatio"), -1)).size(), 1);
    // Zone drives the zone picker. Reverting it to a bare string would put the
    // user back to hand-typing a braced UUID out of a layout file.
    QCOMPARE(kindByWire.value(QStringLiteral("zone")), QStringLiteral("zone"));

    const auto opWires = [&](const QString& wire) {
        QSet<QString> s;
        for (const QVariant& v : controller.operatorsForField(valueByWire.value(wire, -1))) {
            s.insert(v.toMap().value(QStringLiteral("wire")).toString());
        }
        return s;
    };
    // A zone UUID only means anything compared whole: no substring or regex
    // operator, just Equals.
    QCOMPARE(opWires(QStringLiteral("zone")), QSet<QString>{QStringLiteral("equals")});
    const QSet<QString> widthOps = opWires(QStringLiteral("width"));
    QVERIFY(widthOps.contains(QStringLiteral("lessThan")));
    QVERIFY(widthOps.contains(QStringLiteral("greaterThan")));
    QVERIFY(widthOps.contains(QStringLiteral("equals")));
    QCOMPARE(opWires(QStringLiteral("isTransient")), QSet<QString>{QStringLiteral("equals")});
    // The screen-shape fields' operator sets, pinned exactly: a size compares
    // as a number and nothing else, and a ratio token only means anything
    // compared whole.
    const QSet<QString> numericOps{QStringLiteral("equals"), QStringLiteral("greaterThan"), QStringLiteral("lessThan")};
    QCOMPARE(opWires(QStringLiteral("screenWidth")), numericOps);
    QCOMPARE(opWires(QStringLiteral("screenHeight")), numericOps);
    QCOMPARE(opWires(QStringLiteral("screenAspectRatio")), QSet<QString>{QStringLiteral("equals")});
}

void TestRuleController::operatorMetadata()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    // AppId (Field enum 0) supports the AppIdMatches operator.
    const QVariantList appOps = controller.operatorsForField(0);
    QVERIFY(std::any_of(appOps.cbegin(), appOps.cend(), [](const QVariant& op) {
        return op.toMap().value(QStringLiteral("wire")).toString() == QLatin1String("appIdMatches");
    }));

    // allOperators() surfaces the FULL operator vocabulary (not a field
    // subset). The leaf editor sizes the operator dropdown to the widest
    // allOperators() label so the operator column lines up across condition
    // rows. That sizing is only correct if allOperators() is a SUPERSET of
    // every field's operator set (otherwise a field operator wider than any
    // measured label would size the column too narrow and elide). Assert the
    // {value, wire, label} shape with non-empty labels and the superset
    // relationship so a regression that drops an operator is caught.
    const QVariantList allOps = controller.allOperators();
    QVERIFY(!allOps.isEmpty());
    QSet<QString> allOperatorWires;
    for (const QVariant& v : allOps) {
        const QVariantMap m = v.toMap();
        QVERIFY(m.contains(QStringLiteral("value")));
        QVERIFY(!m.value(QStringLiteral("wire")).toString().isEmpty());
        QVERIFY(!m.value(QStringLiteral("label")).toString().isEmpty());
        allOperatorWires.insert(m.value(QStringLiteral("wire")).toString());
    }
    for (const QVariant& v : appOps) {
        QVERIFY2(allOperatorWires.contains(v.toMap().value(QStringLiteral("wire")).toString()),
                 "operatorsForField returned an operator absent from allOperators()");
    }
}

void TestRuleController::actionMetadata()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    const QVariantList actions = controller.actionTypes();
    QVERIFY(!actions.isEmpty());
    bool sawFloat = false;
    // Every action carries a picker category; collect the order per wire so the
    // grouping can be spot-checked. Context-domain categories come first
    // (Gaps=0, Engine=1, Snapping=2, Tiling/Algorithm and Tiling/Behavior both
    // =3, Scrolling=4, Overlay=5), then the ONE window-domain bucket, whose
    // numbers order its submenus: Window/Placement=6, Window/Scrolling=7,
    // Window/Appearance=8, Window/Animation=9, Window/Behavior=10,
    // Window/Tab indicator=11, Window/Drop indicator=12. CategoryMenuButton
    // takes a bucket's position from the SMALLEST order in it, so 6 is what
    // puts Window last. An unregistered or uncategorized action falls to
    // Other=99. The old flat "Layout & engine" category was split into
    // Engine / Snapping / Tiling / Scrolling.
    QHash<QString, int> actionCategoryOrder;
    QHash<QString, QString> actionCategoryLabel;
    for (const QVariant& v : actions) {
        const QVariantMap a = v.toMap();
        if (a.value(QStringLiteral("value")).toString() == QLatin1String("float"))
            sawFloat = true;
        QVERIFY(!a.value(QStringLiteral("category")).toString().isEmpty());
        QVERIFY(a.contains(QStringLiteral("categoryOrder")));
        // Every picker entry needs a real translated label: the label table's
        // fallback returns the RAW WIRE STRING, so a future authorable action
        // added without a label branch would silently show "excludePlacement"
        // in the picker while every count-free assertion stays green. The
        // label != wire guard is the picker-side twin of
        // test_rule_model.cpp's summary-label registry loop.
        const QString wire = a.value(QStringLiteral("value")).toString();
        const QString label = a.value(QStringLiteral("label")).toString();
        QVERIFY2(!label.isEmpty(), qPrintable(wire));
        QVERIFY2(label != wire, qPrintable(wire));
        // Description canary: every picker entry carries the info-icon hover
        // help (actionDescription's if-ladder has no compiler exhaustiveness
        // like fieldDescription's switch, so this sweep is what keeps it
        // covering every registered type: an action added without a
        // description entry fails here by name).
        QVERIFY2(!a.value(QStringLiteral("description")).toString().isEmpty(), qPrintable(wire));
        // The structural invariant behind the picker's context/window divider:
        // a top-level bucket takes its side from ONE of its items, so a bucket
        // may never hold both domains. Every window-domain action therefore
        // lives in a `Window/<sub>` submenu and no context-domain action may,
        // which collapses the whole window half into a single bucket the
        // divider can describe honestly. This also pins the shape: bare
        // "Window" would be a direct item sitting above the submenus, the
        // mixed flat-list-plus-submenus layout this organization replaced.
        //
        // The comparison is against the TRANSLATED label, which holds because
        // a headless unit run loads no catalog so tr() returns its source
        // string. That is the same coupling the strip-axis label rows below
        // rely on, and the file-level convention here. Loading translations in
        // this target would break both at once, so they move together.
        const QString category = a.value(QStringLiteral("category")).toString();
        const bool windowDomain = a.value(QStringLiteral("domain")).toString() == QLatin1String("window");
        const QString whereFailed = wire + QLatin1String(" -> ") + category;
        QVERIFY2(category != QLatin1String("Window"), qPrintable(whereFailed));
        QVERIFY2(windowDomain == category.startsWith(QLatin1String("Window/")), qPrintable(whereFailed));
        actionCategoryOrder.insert(wire, a.value(QStringLiteral("categoryOrder")).toInt());
        actionCategoryLabel.insert(wire, category);
    }
    QVERIFY(sawFloat);
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setInnerGap"), -1), 0); // Gaps (context)
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setEngineMode"), -1), 1); // Engine (context)
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setSnappingLayout"), -1), 2); // Snapping (context)
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setTilingAlgorithm"), -1), 3); // Tiling (context)
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setAlgorithmParam"), -1), 3); // Tiling (context)
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setCenterFocusedColumn"), -1), 4); // Scrolling (context)
    // Each Window submenu carries its own number, which is what orders the
    // submenus inside the bucket. Pin the label too: the order alone cannot
    // tell Window/Scrolling apart from a stray top-level bucket that happens
    // to sort at 7.
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("openTabbed"), -1), 7);
    QCOMPARE(actionCategoryLabel.value(QStringLiteral("openTabbed")), QStringLiteral("Window/Scrolling"));
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("overrideOverlayShader"), -1), 5); // Overlay (context)
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("excludeAnimations"), -1), 9);
    QCOMPARE(actionCategoryLabel.value(QStringLiteral("excludeAnimations")), QStringLiteral("Window/Animation"));
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setOpacity"), -1), 8);
    QCOMPARE(actionCategoryLabel.value(QStringLiteral("setOpacity")), QStringLiteral("Window/Appearance"));
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("exclude"), -1), 6);
    QCOMPARE(actionCategoryLabel.value(QStringLiteral("exclude")), QStringLiteral("Window/Placement"));
    // The scoped exclusion siblings: placement rides Window/Placement with the
    // blanket Exclude; decorations rides Window/Appearance with the border
    // family. A descriptor category typo on either would land it in the wrong
    // picker bucket (or Other=99) with no other test noticing.
    QCOMPARE(actionCategoryLabel.value(QStringLiteral("excludePlacement")), QStringLiteral("Window/Placement"));
    QCOMPARE(actionCategoryLabel.value(QStringLiteral("excludeDecorations")), QStringLiteral("Window/Appearance"));
    // The two behavior overrides are the reason Window/Behavior exists: the
    // stacking layer and the pointer scroll multiplier are neither placement
    // nor looks, and the scroll multiplier in particular must NOT drift into
    // Window/Scrolling, which is the scrolling engine's per-window arm.
    QCOMPARE(actionCategoryLabel.value(QStringLiteral("setWindowLayer")), QStringLiteral("Window/Behavior"));
    QCOMPARE(actionCategoryLabel.value(QStringLiteral("scrollFactor")), QStringLiteral("Window/Behavior"));
    // The placement lock keeps a window where its engine placed it, in every
    // mode, so it sits with the placement actions, not under Window/Scrolling.
    QCOMPARE(actionCategoryLabel.value(QStringLiteral("keepPlacement")), QStringLiteral("Window/Placement"));
    // The per-window indicator colors: window-domain, so they sit in the
    // Window bucket, one hop from the context-domain half of each family under
    // Scrolling. Keeping a family whole would put window actions above the
    // divider (see actionCategory()'s tabIndicator branch).
    QCOMPARE(actionCategoryLabel.value(QStringLiteral("tabColorActive")), QStringLiteral("Window/Tab indicator"));
    QCOMPARE(actionCategoryLabel.value(QStringLiteral("setTabIndicatorActiveColor")),
             QStringLiteral("Scrolling/Tab indicator"));
    QCOMPARE(actionCategoryLabel.value(QStringLiteral("dropIndicatorColor")), QStringLiteral("Window/Drop indicator"));
    QCOMPARE(actionCategoryLabel.value(QStringLiteral("setDropIndicatorColor")),
             QStringLiteral("Scrolling/Drop indicator"));
    // The per-context scrolling behavior toggles and enums ride the Scrolling bucket
    // with the sizing knobs they sit beside. Every one of them shares the
    // `layoutEngine` descriptor category with the engine controls, so the
    // bucket is decided by a hand-written per-type dispatch: an action left
    // out of that list falls through to Engine=1 and lands in the wrong
    // submenu with nothing else noticing. Pin the whole set rather than a
    // sample, because the omission is per type.
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setScrollAlwaysCenterSingleColumn"), -1), 4);
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setScrollCenterShortColumns"), -1), 4);
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setScrollRespectMinimumSize"), -1), 4);
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setScrollCropStraddlers"), -1), 4);
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setScrollFocusNewWindows"), -1), 4);
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setScrollSmartGaps"), -1), 4);
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setScrollFocusFollowsMouse"), -1), 4);
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setScrollFocusFollowsMouseMaxScroll"), -1), 4);
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setScrollStickyWindowHandling"), -1), 4);
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setScrollStripAxis"), -1), 4);
    // The per-window Open* actions are window-domain and ride the
    // Window/Scrolling submenu, the same way openTabbed above does. A miss
    // here drops them into the context-domain Scrolling bucket, above the
    // picker's divider.
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("openMaximized"), -1), 7);
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("openFocused"), -1), 7);
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("openTabGroup"), -1), 7);
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("openFullscreen"), -1), 7);
    // The unfloat fallback is a windowManagement action, riding
    // Window/Placement with the blanket Exclude.
    QCOMPARE(actionCategoryOrder.value(QStringLiteral("setUnfloatFallbackToZone"), -1), 6);

    // The strip-axis option labels: the exact summary strings the editor
    // combo and the rule row render, matching the Strip direction card's own
    // wording. A token that falls through enumOptionLabel shows its raw wire
    // spelling in the UI with everything else green.
    QCOMPARE(RuleAuthoring::enumOptionLabel(QString(ActionType::SetScrollStripAxis), QString(ActionParam::Value),
                                            QString(StripAxisToken::Auto)),
             QStringLiteral("Match the screen shape"));
    QCOMPARE(RuleAuthoring::enumOptionLabel(QString(ActionType::SetScrollStripAxis), QString(ActionParam::Value),
                                            QString(StripAxisToken::Horizontal)),
             QStringLiteral("Side to side"));
    QCOMPARE(RuleAuthoring::enumOptionLabel(QString(ActionType::SetScrollStripAxis), QString(ActionParam::Value),
                                            QString(StripAxisToken::Vertical)),
             QStringLiteral("Top to bottom"));
}

void TestRuleController::boolActionPolaritySweep()
{
    // The bool-phrase canary: EVERY registered action whose Value param is a
    // bool must answer boolActionStateLabel with a non-empty, distinct phrase
    // for both polarities. A new bool action added without its phrases used
    // to render the raw wire string in the rule row with the whole suite
    // green. This is the future-miss net.
    //
    // Its own slot, because QVERIFY aborts the whole slot: as the tail of
    // authoringMetadata it was unreachable whenever anything above it failed,
    // which is exactly when a net matters most.
    int boolActions = 0;
    const QStringList allTypes = PhosphorRules::ActionRegistry::instance().registeredTypes();
    for (const QString& type : allTypes) {
        const auto desc = PhosphorRules::ActionRegistry::instance().descriptor(type);
        QVERIFY(desc.has_value());
        bool valueIsBool = false;
        for (const auto& param : desc->params) {
            if (param.key == QString(ActionParam::Value) && param.kind == QLatin1String("bool")) {
                valueIsBool = true;
            }
        }
        if (!valueIsBool) {
            continue;
        }
        ++boolActions;
        const QString onLabel = RuleAuthoring::boolActionStateLabel(type, true);
        const QString offLabel = RuleAuthoring::boolActionStateLabel(type, false);
        QVERIFY2(!onLabel.isEmpty() && !offLabel.isEmpty(),
                 qPrintable(QStringLiteral("bool action %1 lacks a polarity phrase").arg(type)));
        QVERIFY2(onLabel != offLabel,
                 qPrintable(QStringLiteral("bool action %1 renders both polarities identically").arg(type)));
    }
    QVERIFY2(boolActions > 10, "the bool-action sweep must actually cover the family, not an empty set");
}

void TestRuleController::promotedLeafRootRoundTrips()
{
    // The C++ half of the editor's leaf-root promotion. Every guided starting
    // point seeds a BARE LEAF as the whole match, and MatchExpressionEditor
    // wraps it into `all:[existingLeaf, blankLeaf]` when the user adds a
    // second condition. That shape reaches the store, so the contract it has
    // to satisfy is pinned here. The QML side has no test harness in this
    // tree, and the shape is the part that persists.
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    const QVariantMap seeded = controller.newEmptyRule(QStringLiteral("application"));
    QVariantMap leaf = seeded.value(QStringLiteral("match")).toMap();
    // The seeded subject really is a bare leaf. That is the premise the promotion
    // exists for. If this ever becomes a composite, the promote row stops
    // rendering and this test is measuring nothing.
    QVERIFY2(leaf.contains(QStringLiteral("field")), "the application subject must seed a bare leaf");
    leaf[QStringLiteral("value")] = QStringLiteral("org.kde.dolphin");

    const QVariantMap blank{{QStringLiteral("field"), QString()},
                            {QStringLiteral("op"), QString()},
                            {QStringLiteral("value"), QString()}};
    QVariantMap promoted = seeded;
    promoted[QStringLiteral("match")] = QVariantMap{{QStringLiteral("all"), QVariantList{leaf, blank}}};
    promoted[QStringLiteral("actions")] = QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("float")}}};

    // A half-filled group must not become a stored rule. The blank leaf makes
    // MatchExpression::fromJson reject the WHOLE expression, so accepting it
    // would either drop the user's filled condition or leave a match-everything
    // catch-all behind. The editor gates Save on its own filled-leaves check;
    // this pins that the store refuses it too, for every path that does not go
    // through the editor (D-Bus, import, a hand-edited rules.json).
    QVERIFY2(controller.addRuleFromJson(promoted).isEmpty(),
             "a promoted group with a blank second condition must not be storable");
    QCOMPARE(controller.model()->rowCount(), 0);

    // Fill the second condition and the rule commits, with the FIRST leaf
    // preserved intact. The promotion embeds the original by reference, so a
    // regression that rebuilt it instead would surface as a lost field/value.
    QVariantMap filled = blank;
    filled[QStringLiteral("field")] = QStringLiteral("windowClass");
    filled[QStringLiteral("op")] = QStringLiteral("contains");
    filled[QStringLiteral("value")] = QStringLiteral("dolphin");
    promoted[QStringLiteral("match")] = QVariantMap{{QStringLiteral("all"), QVariantList{leaf, filled}}};

    const QString id = controller.addRuleFromJson(promoted);
    QVERIFY2(!id.isEmpty(), "a fully filled promoted group must be storable");

    const QVariantMap stored = controller.ruleJson(id);
    const QVariantList children = stored.value(QStringLiteral("match")).toMap().value(QStringLiteral("all")).toList();
    QCOMPARE(children.size(), 2);
    QCOMPARE(children.at(0).toMap().value(QStringLiteral("field")).toString(), QStringLiteral("appId"));
    QCOMPARE(children.at(0).toMap().value(QStringLiteral("value")).toString(), QStringLiteral("org.kde.dolphin"));
    QCOMPARE(children.at(1).toMap().value(QStringLiteral("field")).toString(), QStringLiteral("windowClass"));

    // Still a window-property match, so the picker keeps offering
    // window-domain actions rather than flipping to the context half.
    QVERIFY(!controller.matchIsContextOnly(stored.value(QStringLiteral("match")).toMap()));
}

void TestRuleController::matchIsContextOnlyClassifies()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    // Empty / catch-all match: context-only by definition (no leaves).
    QVERIFY(controller.matchIsContextOnly(QVariantMap{}));

    QVariantMap allEmpty;
    allEmpty[QStringLiteral("all")] = QVariantList{};
    QVERIFY(controller.matchIsContextOnly(allEmpty));

    // Single context leaf: context-only.
    QVariantMap screenLeaf;
    screenLeaf[QStringLiteral("field")] = QStringLiteral("screenId");
    screenLeaf[QStringLiteral("op")] = QStringLiteral("equals");
    screenLeaf[QStringLiteral("value")] = QStringLiteral("DP-1");
    QVERIFY(controller.matchIsContextOnly(screenLeaf));

    // Single window leaf: NOT context-only.
    QVariantMap appLeaf;
    appLeaf[QStringLiteral("field")] = QStringLiteral("appId");
    appLeaf[QStringLiteral("op")] = QStringLiteral("equals");
    appLeaf[QStringLiteral("value")] = QStringLiteral("firefox");
    QVERIFY(!controller.matchIsContextOnly(appLeaf));

    // An All{} carrying a window leaf: NOT context-only.
    QVariantMap mixedAll;
    QVariantList children;
    children.append(screenLeaf);
    children.append(appLeaf);
    mixedAll[QStringLiteral("all")] = children;
    QVERIFY(!controller.matchIsContextOnly(mixedAll));
}

void TestRuleController::validationIssuesForJsonFlags()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    // Clean rule: window match + Float action → no issues.
    QVariantMap clean = controller.newEmptyRule(QStringLiteral("application"));
    QVariantMap appLeaf;
    appLeaf[QStringLiteral("field")] = QStringLiteral("appId");
    appLeaf[QStringLiteral("op")] = QStringLiteral("equals");
    appLeaf[QStringLiteral("value")] = QStringLiteral("firefox");
    clean[QStringLiteral("match")] = appLeaf;
    QVariantList cleanActions;
    QVariantMap floatAction;
    floatAction[QStringLiteral("type")] = QStringLiteral("float");
    cleanActions.append(floatAction);
    clean[QStringLiteral("actions")] = cleanActions;
    QCOMPARE(controller.validationIssuesForJson(clean).size(), 0);

    // Bad rule: same window match + SetEngineMode action → one issue at
    // index 0, pointing at the offending action.
    QVariantMap bad = clean;
    QVariantList badActions;
    QVariantMap engine;
    engine[QStringLiteral("type")] = QStringLiteral("setEngineMode");
    engine[QStringLiteral("mode")] = QStringLiteral("autotile");
    badActions.append(engine);
    bad[QStringLiteral("actions")] = badActions;
    const QVariantList issues = controller.validationIssuesForJson(bad);
    QCOMPARE(issues.size(), 1);
    const QVariantMap issue = issues.first().toMap();
    QCOMPARE(issue.value(QStringLiteral("actionIndex")).toInt(), 0);
    QCOMPARE(issue.value(QStringLiteral("actionType")).toString(), QStringLiteral("setEngineMode"));
    QVERIFY(!issue.value(QStringLiteral("message")).toString().isEmpty());

    // Partial rule (no actions yet) → zero issues; the editor only flags
    // once the user has picked an action.
    QVariantMap partial = clean;
    partial[QStringLiteral("actions")] = QVariantList{};
    QCOMPARE(controller.validationIssuesForJson(partial).size(), 0);

    // An action whose TYPE is picked but whose required param is still empty
    // (what every seeded rule template hands the editor). RuleAction::fromJson
    // drops it, so saving would silently lose the action. It has to surface
    // as an issue or the Save button stays enabled over a rule that will not
    // survive the round trip.
    QVariantMap unfilled = clean;
    QVariantMap route;
    route[QStringLiteral("type")] = QStringLiteral("routeToScreen");
    route[QStringLiteral("targetScreenId")] = QString();
    unfilled[QStringLiteral("actions")] = QVariantList{route};
    const QVariantList unfilledIssues = controller.validationIssuesForJson(unfilled);
    QCOMPARE(unfilledIssues.size(), 1);
    const QVariantMap unfilledIssue = unfilledIssues.first().toMap();
    QCOMPARE(unfilledIssue.value(QStringLiteral("code")).toInt(),
             static_cast<int>(PhosphorRules::ValidationIssue::Code::IncompleteActionPayload));
    QCOMPARE(unfilledIssue.value(QStringLiteral("actionIndex")).toInt(), 0);
    QCOMPARE(unfilledIssue.value(QStringLiteral("actionType")).toString(), QStringLiteral("routeToScreen"));

    // Discriminator: the same action WITH its picker filled is clean, so the
    // issue above is the empty param and not the action type.
    route[QStringLiteral("targetScreenId")] = QStringLiteral("DP-1");
    unfilled[QStringLiteral("actions")] = QVariantList{route};
    QCOMPARE(controller.validationIssuesForJson(unfilled).size(), 0);

    // A type-less placeholder row (the user added an action but has not
    // picked a type) raises NO issue here: the editor's completeness gate
    // owns that case, and the library's co-located-exclusion check would
    // otherwise name the placeholder with an empty action label.
    QVariantMap placeholder = clean;
    QVariantMap blank;
    blank[QStringLiteral("type")] = QString();
    QVariantMap exclude;
    exclude[QStringLiteral("type")] = QStringLiteral("exclude");
    placeholder[QStringLiteral("actions")] = QVariantList{exclude, blank};
    QCOMPARE(controller.validationIssuesForJson(placeholder).size(), 0);
}

void TestRuleController::asyncCommitAndRevertAreInvokable()
{
    // Pin the QML-facing commit contract: asyncCommit(bool) is the
    // escape hatch the daemonChangedWhileDirty banner uses, and
    // revert() backs its "Discard and reload" action. Both must
    // stay Q_INVOKABLE or the banner breaks at runtime.
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    const QMetaObject* mo = controller.metaObject();
    QVERIFY2(mo->indexOfMethod("asyncCommit(bool)") >= 0,
             "RuleController::asyncCommit must remain Q_INVOKABLE — QML's daemon-changed banner depends on it");
    QVERIFY2(mo->indexOfMethod("revert()") >= 0,
             "RuleController::revert must remain Q_INVOKABLE — the daemon-changed banner's "
             "'Discard and reload' action calls it directly from QML");
}

/// A Discard of a page with no staged edit discards nothing, so it succeeds
/// at once, as a Save of a clean page does. The placement service is absent
/// here, so a refetch would fail.
void TestRuleController::discardOfACleanPageSucceedsWithoutThePlacementService()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    QVERIFY(!controller.isDirty());
    QSignalSpy results(&controller, &RuleController::discardResult);
    controller.discard();
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.at(0).at(0).toBool(), true);
    QVERIFY(results.at(0).at(1).toString().isEmpty());
}

/// stageUserRules is the profile-activation staging path, a public entry
/// that bypasses addRule. It must enforce the same boundary: an invalid rule
/// (constructed directly; Rule::fromJson cannot produce one) is dropped
/// rather than staged, because one invalid rule in the model poisons the
/// eventual Save whole. The valid rule replaces the previous user subset.
void TestRuleController::stageUserRulesEnforcesTheAddRuleBoundary()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    // Seed one user rule through the normal CRUD path.
    QVariantMap seeded = controller.newEmptyRule(QStringLiteral("application"));
    seeded[QStringLiteral("actions")] = QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("float")}}};
    QVERIFY(!controller.addRuleFromJson(seeded).isEmpty());
    QCOMPARE(controller.model()->rowCount(), 1);

    // A rule isValid() rejects (zero actions) but with an otherwise sound
    // id + match, only constructible programmatically.
    Rule bad;
    bad.id = QUuid::createUuid();
    bad.name = QStringLiteral("invalid");
    bad.match = MatchExpression::makeLeaf(Field::AppId, Operator::Equals, QStringLiteral("x"));

    Rule good;
    good.id = QUuid::createUuid();
    good.name = QStringLiteral("valid");
    good.match = MatchExpression::makeLeaf(Field::AppId, Operator::Equals, QStringLiteral("y"));
    RuleAction floatAction;
    floatAction.type = QString(ActionType::Float);
    good.actions = {floatAction};
    QVERIFY(!bad.isValid());
    QVERIFY(good.isValid());

    controller.stageUserRules({bad, good});

    // The invalid rule was dropped at the boundary; the valid one replaced
    // the seeded user subset wholesale.
    QCOMPARE(controller.model()->rowCount(), 1);
    QCOMPARE(controller.model()->rules().first().id, good.id);
}

/// Staging into a CLEAN controller must raise the commit gate, not only the
/// badge. The two ride different mechanisms: the Rules page badge derives from
/// the value-based userRulesDirty(), while asyncCommit refuses to push and
/// reload() overwrites the model whenever m_dirty is false. A regression that
/// stages the profile's rules without flipping isDirty() therefore badges the
/// page while the global Save silently commits nothing and the next daemon
/// broadcast erases the staged set. That is why this asserts the BOOLEAN,
/// not the badge. The boundary test above cannot catch it: it seeds through
/// addRuleFromJson first, which is already dirty by then.
void TestRuleController::stageUserRulesRaisesTheCommitGate()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    QVERIFY(!controller.isDirty());

    Rule good;
    good.id = QUuid::createUuid();
    good.name = QStringLiteral("profile rule");
    good.match = MatchExpression::makeLeaf(Field::AppId, Operator::Equals, QStringLiteral("z"));
    RuleAction floatAction;
    floatAction.type = QString(ActionType::Float);
    good.actions = {floatAction};
    QVERIFY(good.isValid());

    QSignalSpy dirtySpy(&controller, &RuleController::dirtyChanged);
    controller.stageUserRules({good});

    QVERIFY(controller.isDirty());
    QVERIFY(controller.userRulesDirty());
    QCOMPARE(dirtySpy.count(), 1);

    // Re-staging while already dirty keeps the gate up and still notifies, so
    // the reconcile re-runs against the new model contents.
    controller.stageUserRules({good});
    QVERIFY(controller.isDirty());
    QCOMPARE(dirtySpy.count(), 2);
}

void TestRuleController::zoneListProvidersPublishOnlyOnChange()
{
    const auto option = [](const QString& id, const QString& displayName) {
        QVariantMap m;
        m[QStringLiteral("id")] = id;
        m[QStringLiteral("displayName")] = displayName;
        return QVariant(m);
    };
    // Declared before the controller, so they outlive it: the providers below
    // read them by reference.
    QVariantList options{
        option(QStringLiteral("{a1b2c3d4-0000-0000-0000-000000000001}"), QStringLiteral("Columns — Left"))};
    QStringList names{QStringLiteral("Left")};

    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    QSignalSpy namesSpy(&controller, &RuleController::zoneNamesChanged);
    QSignalSpy optionsSpy(&controller, &RuleController::zoneMatchOptionsChanged);

    // Installing a provider publishes its own list at once, so the picker is
    // populated before the first registry reload, and leaves the other alone.
    controller.setZoneMatchOptionsProvider([&options]() {
        return options;
    });
    QCOMPARE(optionsSpy.count(), 1);
    QCOMPARE(namesSpy.count(), 0);
    QCOMPARE(controller.zoneMatchOptions(), options);
    controller.setZoneNamesProvider([&names]() {
        return names;
    });
    QCOMPARE(namesSpy.count(), 1);
    QCOMPARE(optionsSpy.count(), 1);
    QCOMPARE(controller.zoneNames(), names);

    // A refresh with nothing changed emits neither signal.
    controller.refreshZoneLists();
    QCOMPARE(optionsSpy.count(), 1);
    QCOMPARE(namesSpy.count(), 1);

    // A zone rename changes the option label but not the id, and must still
    // republish the options.
    options = {option(QStringLiteral("{a1b2c3d4-0000-0000-0000-000000000001}"), QStringLiteral("Columns — Media"))};
    controller.refreshZoneLists();
    QCOMPARE(optionsSpy.count(), 2);
    QCOMPARE(controller.zoneMatchOptions(), options);
    QCOMPARE(namesSpy.count(), 1);

    // The name list is re-read on a registry reload too, independently of
    // the options: a change to it alone republishes it alone.
    names = {QStringLiteral("Media")};
    controller.refreshZoneLists();
    QCOMPARE(namesSpy.count(), 2);
    QCOMPARE(controller.zoneNames(), names);
    QCOMPARE(optionsSpy.count(), 2);

    // Clearing a provider keeps its last published list and stays silent, so
    // a refresh landing during teardown cannot blank an open picker. Each
    // list is guarded on its own.
    const QVariantList lastOptions = controller.zoneMatchOptions();
    controller.setZoneMatchOptionsProvider({});
    options.clear();
    controller.refreshZoneLists();
    QCOMPARE(optionsSpy.count(), 2);
    QCOMPARE(controller.zoneMatchOptions(), lastOptions);

    const QStringList lastNames = controller.zoneNames();
    controller.setZoneNamesProvider({});
    names.clear();
    controller.refreshZoneLists();
    QCOMPARE(namesSpy.count(), 2);
    QCOMPARE(controller.zoneNames(), lastNames);
}

namespace {

/// A window rule that floats every window on desktop @p desktop.
Rule floatOnDesktop(int desktop, const QUuid& id = QUuid::createUuid())
{
    Rule rule;
    rule.id = id;
    rule.name = QStringLiteral("float on desktop");
    rule.match = MatchExpression::makeLeaf(Field::VirtualDesktop, Operator::Equals, desktop);
    RuleAction floatAction;
    floatAction.type = QString(ActionType::Float);
    rule.actions = {floatAction};
    return rule;
}

/// A window rule that floats one application, on every desktop.
Rule floatApp(const QString& appId)
{
    Rule rule = floatOnDesktop(1);
    rule.name = QStringLiteral("float app");
    rule.match = MatchExpression::makeLeaf(Field::AppId, Operator::Equals, appId);
    return rule;
}

/// @p rules as the daemon's getAllRules answers them.
QString rulesJson(const QList<Rule>& rules)
{
    RuleSet set;
    set.setRules(rules);
    return QString::fromUtf8(QJsonDocument(set.toJson()).toJson(QJsonDocument::Compact));
}

/// Hands @p json to @p controller as a reply of getAllRules.
bool daemonReplies(RuleController& controller, const QString& json, bool fromRevert)
{
    return QMetaObject::invokeMethod(&controller, "onDaemonRules", Q_ARG(QString, json), Q_ARG(bool, fromRevert));
}

/// Hands @p rules to @p controller as a reply of getAllRules.
bool daemonAnswers(RuleController& controller, const QList<Rule>& rules, bool fromRevert)
{
    return daemonReplies(controller, rulesJson(rules), fromRevert);
}

/// The desktop that the only VirtualDesktop leaf of @p rule names.
int desktopOf(const Rule& rule)
{
    return rule.match.predicate().value.toInt();
}

/// A completed DaemonReply carrying a rules JSON payload.
RuleController::DaemonReply answeredPayload(const QString& payload)
{
    return RuleController::DaemonReply{.ok = true, .payload = payload, .accepted = false, .errorMessage = {}};
}

/// A completed DaemonReply carrying a setAllRules acceptance boolean.
RuleController::DaemonReply answeredAccepted(bool accepted)
{
    return RuleController::DaemonReply{.ok = true, .payload = {}, .accepted = accepted, .errorMessage = {}};
}

/// A failed DaemonReply.
RuleController::DaemonReply failedReply()
{
    return RuleController::DaemonReply{.ok = false,
                                       .payload = {},
                                       .accepted = false,
                                       .errorMessage = QStringLiteral("the daemon did not answer")};
}

/// The rules of a setAllRules payload.
QList<Rule> pushedRules(const QString& json)
{
    return RuleSet::fromJson(QJsonDocument::fromJson(json.toUtf8()).object()).value_or(RuleSet{}).rules();
}

/// Daemon calls that never touch a socket: getAllRules answers @p rules, and
/// setAllRules answers @p accepted.
RuleController::DaemonCalls fakeDaemon(const QList<Rule>& rules, bool accepted)
{
    return {
        .getAllRules =
            [rules](std::function<void(RuleController::DaemonReply)> done) {
                done(answeredPayload(rulesJson(rules)));
            },
        .setAllRules =
            [accepted](const QString&, std::function<void(RuleController::DaemonReply)> done) {
                done(answeredAccepted(accepted));
            },
        .resetManagedDefaults = {},
    };
}

/// Desktop 1 of four removed. Desktops 2, 3 and 4 become 1, 2 and 3.
PhosphorEngine::DesktopRemap firstOfFourRemoved()
{
    return PhosphorEngine::DesktopRemap::fromIds(
        {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d")},
        {QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d")});
}

/// Desktop 1 of three removed. Desktops 2 and 3 become 1 and 2.
PhosphorEngine::DesktopRemap firstOfThreeRemoved()
{
    return PhosphorEngine::DesktopRemap::fromIds({QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d")},
                                                 {QStringLiteral("c"), QStringLiteral("d")});
}

/// The rule with @p id in @p rules.
Rule ruleWithId(const QList<Rule>& rules, const QUuid& id)
{
    const auto it = std::find_if(rules.cbegin(), rules.cend(), [&id](const Rule& r) {
        return r.id == id;
    });
    return it != rules.cend() ? *it : Rule{};
}

} // namespace

/// A new rule that the page stages for desktop 3, while no saved rule names
/// a desktop: the daemon has nothing to move, and sends no rulesChanged.
/// The staged rule moves with its desktop, so Apply writes it for that
/// desktop and not for the one that has number 3 now.
void TestRuleController::draftRuleFollowsItsDesktopThroughARenumber()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    QVERIFY(daemonAnswers(controller, {}, true));
    const Rule draft = floatOnDesktop(3);
    controller.stageUserRules({draft});
    QVERIFY(controller.isDirty());

    controller.renumberDesktops(firstOfFourRemoved());

    QCOMPARE(desktopOf(ruleWithId(controller.model()->rules(), draft.id)), 2);
    QVERIFY(controller.isDirty());
    QVERIFY(controller.userRulesDirty());
    QVERIFY(!controller.daemonChangedWhileDirty());
}

/// A saved rule names desktop 3, and the page has an unsaved edit. The
/// daemon moves the saved rule to desktop 2 and sends rulesChanged. The
/// page moved its snapshot and its draft the same way, so the daemon's set
/// is no conflict, and a save writes desktop 2, not the old number.
void TestRuleController::daemonRemapAfterARenumberIsNoConflict()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    const Rule saved = floatOnDesktop(3);
    QVERIFY(daemonAnswers(controller, {saved}, true));
    controller.stageUserRules({saved, floatApp(QStringLiteral("z"))});
    QVERIFY(controller.isDirty());

    controller.renumberDesktops(firstOfFourRemoved());
    QVERIFY(daemonAnswers(controller, {floatOnDesktop(2, saved.id)}, false));

    QVERIFY(!controller.daemonChangedWhileDirty());
    QVERIFY(controller.isDirty());
    QCOMPARE(desktopOf(ruleWithId(controller.model()->rules(), saved.id)), 2);
}

/// The daemon's rulesChanged can come before the page hears of the renumber.
/// It then differs from the old snapshot and raises the conflict. The
/// renumber that follows moves the snapshot to the daemon's set, and the
/// conflict goes.
void TestRuleController::daemonRemapBeforeTheRenumberClearsTheConflict()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    const Rule saved = floatOnDesktop(3);
    QVERIFY(daemonAnswers(controller, {saved}, true));
    controller.stageUserRules({saved, floatApp(QStringLiteral("z"))});

    QVERIFY(daemonAnswers(controller, {floatOnDesktop(2, saved.id)}, false));
    QVERIFY(controller.daemonChangedWhileDirty());

    controller.renumberDesktops(firstOfFourRemoved());

    QVERIFY(!controller.daemonChangedWhileDirty());
    QCOMPARE(desktopOf(ruleWithId(controller.model()->rules(), saved.id)), 2);
}

/// A write by someone else still raises the conflict after a renumber.
void TestRuleController::foreignWriteAfterARenumberStillConflicts()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    const Rule saved = floatOnDesktop(3);
    QVERIFY(daemonAnswers(controller, {saved}, true));
    controller.stageUserRules({saved, floatApp(QStringLiteral("z"))});

    controller.renumberDesktops(firstOfFourRemoved());
    QVERIFY(daemonAnswers(controller, {floatOnDesktop(2, saved.id), floatApp(QStringLiteral("other"))}, false));

    QVERIFY(controller.daemonChangedWhileDirty());
    QCOMPARE(controller.model()->rules().size(), 2);
}

/// While dynamic workspaces run, the daemon holds the window rules through a
/// renumber and moves only the context settings. The page does the same, so
/// the daemon's rulesChanged is no conflict and a save keeps the window rule
/// as written.
void TestRuleController::liveWorkspacesHoldTheWindowRulesOfADraft()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    controller.setWindowRulesHeldProvider([] {
        return true;
    });
    const Rule windowRule = floatOnDesktop(3);
    const Rule setting = ContextRuleBridge::makeDisableRule(QStringLiteral("off"), QString(), 3, QString(),
                                                            QStringLiteral("snapping"), 0);
    QVERIFY(daemonAnswers(controller, {windowRule, setting}, true));
    controller.stageUserRules({windowRule, setting, floatApp(QStringLiteral("z"))});

    controller.renumberDesktops(firstOfFourRemoved());

    const QList<Rule> staged = controller.model()->rules();
    QCOMPARE(desktopOf(ruleWithId(staged, windowRule.id)), 3);
    QVERIFY(ruleWithId(staged, setting.id).id.isNull());
    const QList<Rule> movedSetting{ContextRuleBridge::makeDisableRule(QStringLiteral("off"), QString(), 2, QString(),
                                                                      QStringLiteral("snapping"), 0)};
    QVERIFY(!ruleWithId(staged, movedSetting.first().id).id.isNull());

    QVERIFY(daemonAnswers(controller, {windowRule, movedSetting.first()}, false));
    QVERIFY(!controller.daemonChangedWhileDirty());
}

/// The daemon answers that it moves the window rules: the page moves them.
void TestRuleController::windowRulesMoveWhenTheDaemonDoesNotHoldThem()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    controller.setWindowRulesHeldProvider([] {
        return false;
    });
    QVERIFY(daemonAnswers(controller, {}, true));
    const Rule draft = floatOnDesktop(3);
    controller.stageUserRules({draft});

    controller.renumberDesktops(firstOfFourRemoved());

    QCOMPARE(desktopOf(ruleWithId(controller.model()->rules(), draft.id)), 2);
}

/// A reply that cannot be read cannot be compared with the snapshot. On a
/// dirty page it raises the conflict, and a later renumber does not clear it
/// through an older set.
void TestRuleController::unreadableDaemonReplyKeepsTheConflict()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    const Rule saved = floatApp(QStringLiteral("a"));
    QVERIFY(daemonAnswers(controller, {saved}, true));
    controller.stageUserRules({saved, floatApp(QStringLiteral("z"))});
    QVERIFY(daemonAnswers(controller, {saved}, false));
    QVERIFY(!controller.daemonChangedWhileDirty());

    QVERIFY(daemonReplies(controller, QStringLiteral("{not json"), false));
    QVERIFY(controller.daemonChangedWhileDirty());
    controller.renumberDesktops(firstOfFourRemoved());
    QVERIFY(controller.daemonChangedWhileDirty());

    QVERIFY(daemonReplies(controller, QString(), false));
    QVERIFY(controller.daemonChangedWhileDirty());
}

/// A clean page moves its rules with the renumber, and the daemon's moved
/// set then loads as the same rules. The page stays clean.
void TestRuleController::cleanPageTakesTheDaemonsMovedRules()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    const Rule saved = floatOnDesktop(3);
    QVERIFY(daemonAnswers(controller, {saved}, true));
    QVERIFY(!controller.isDirty());

    controller.renumberDesktops(firstOfFourRemoved());
    QVERIFY(!controller.userRulesDirty());
    QVERIFY(daemonAnswers(controller, {floatOnDesktop(2, saved.id)}, false));

    QVERIFY(!controller.isDirty());
    QVERIFY(!controller.userRulesDirty());
    QCOMPARE(desktopOf(ruleWithId(controller.model()->rules(), saved.id)), 2);
}

/// A renumber that the page hears while its save is on the wire can come
/// before the daemon takes the save. The daemon then holds the saved rules
/// in the old numbering. The page pushes the moved rules once more, and
/// reports the save only when the daemon holds them. The page is then clean,
/// so a Discard loads the moved rules and not the old numbers.
void TestRuleController::renumberDuringASaveSavesTheMovedRules()
{
    auto pushes = std::make_shared<QStringList>();
    RuleController::DaemonCalls calls = fakeDaemon({}, true);
    calls.setAllRules = [pushes](const QString& json, std::function<void(RuleController::DaemonReply)> done) {
        pushes->append(json);
        done(answeredAccepted(true));
    };
    RuleController controller{scopedPageId(QStringLiteral("rules")), calls};
    QVERIFY(daemonAnswers(controller, {}, true));
    const Rule draft = floatOnDesktop(3);
    controller.stageUserRules({draft});
    QSignalSpy applied(&controller, &RuleController::applyResult);

    controller.asyncCommit();
    controller.renumberDesktops(firstOfFourRemoved());

    QTRY_COMPARE(applied.count(), 1);
    QVERIFY(applied.first().at(0).toBool());
    QCOMPARE(pushes->size(), 2);
    QCOMPARE(desktopOf(ruleWithId(pushedRules(pushes->at(0)), draft.id)), 3);
    QCOMPARE(desktopOf(ruleWithId(pushedRules(pushes->at(1)), draft.id)), 2);
    QVERIFY(!controller.isDirty());
    QVERIFY(!controller.userRulesDirty());
    QCOMPARE(desktopOf(ruleWithId(controller.model()->rules(), draft.id)), 2);
}

/// The page pushes the moved rules once only. When the desktops are
/// renumbered again while that push is on the wire, the save fails with a
/// message, and the page stays dirty with the rules in the newest numbering.
void TestRuleController::renumberDuringTheSecondPushFailsTheSave()
{
    auto pushes = std::make_shared<QStringList>();
    RuleController* target = nullptr;
    RuleController::DaemonCalls calls = fakeDaemon({}, true);
    calls.setAllRules = [pushes, &target](const QString& json, std::function<void(RuleController::DaemonReply)> done) {
        pushes->append(json);
        if (pushes->size() == 2) {
            target->renumberDesktops(firstOfThreeRemoved());
        }
        done(answeredAccepted(true));
    };
    RuleController controller{scopedPageId(QStringLiteral("rules")), calls};
    target = &controller;
    QVERIFY(daemonAnswers(controller, {}, true));
    const Rule draft = floatOnDesktop(3);
    controller.stageUserRules({draft});
    QSignalSpy applied(&controller, &RuleController::applyResult);

    controller.asyncCommit();
    controller.renumberDesktops(firstOfFourRemoved());

    QTRY_COMPARE(applied.count(), 1);
    QVERIFY(!applied.first().at(0).toBool());
    QVERIFY(!applied.first().at(1).toString().isEmpty());
    QCOMPARE(pushes->size(), 2);
    QVERIFY(controller.isDirty());
    QVERIFY(controller.userRulesDirty());
    QVERIFY(!controller.daemonChangedWhileDirty());
    QCOMPARE(desktopOf(ruleWithId(controller.model()->rules(), draft.id)), 1);
}

/// The second push of a save fails on the wire. The page keeps the snapshot
/// from before the save, so it stays dirty with the moved rules, and the next
/// save writes them. The page skipped the daemon's rulesChanged during the
/// first push. Its fetch finds the first push in the daemon, which differs
/// from the snapshot, so the page raises the conflict.
void TestRuleController::failedSecondPushKeepsThePageDirty()
{
    const Rule draft = floatOnDesktop(3);
    auto pushes = std::make_shared<int>(0);
    RuleController::DaemonCalls calls = fakeDaemon({floatOnDesktop(2, draft.id)}, true);
    calls.setAllRules = [pushes](const QString&, std::function<void(RuleController::DaemonReply)> done) {
        done(++*pushes == 1 ? answeredAccepted(true) : failedReply());
    };
    RuleController controller{scopedPageId(QStringLiteral("rules")), calls};
    QVERIFY(daemonAnswers(controller, {}, true));
    controller.stageUserRules({draft});
    QSignalSpy applied(&controller, &RuleController::applyResult);

    controller.asyncCommit();
    controller.renumberDesktops(firstOfFourRemoved());
    controller.reload();

    QTRY_COMPARE(applied.count(), 1);
    QVERIFY(!applied.first().at(0).toBool());
    QCOMPARE(*pushes, 2);
    QTRY_VERIFY(controller.daemonReachable());
    QVERIFY(controller.daemonChangedWhileDirty());
    QVERIFY(controller.isDirty());
    QVERIFY(controller.userRulesDirty());
    QCOMPARE(desktopOf(ruleWithId(controller.model()->rules(), draft.id)), 2);
}

/// A second renumber comes while the second push is on the wire, and that
/// push fails. The snapshot from before the save moves with both renumbers,
/// so the page stays dirty with the rules in the newest numbering.
void TestRuleController::renumberDuringAFailedSecondPushKeepsThePageDirty()
{
    auto pushes = std::make_shared<int>(0);
    RuleController* target = nullptr;
    RuleController::DaemonCalls calls = fakeDaemon({}, true);
    calls.setAllRules = [pushes, &target](const QString&, std::function<void(RuleController::DaemonReply)> done) {
        if (++*pushes == 1) {
            done(answeredAccepted(true));
            return;
        }
        target->renumberDesktops(firstOfThreeRemoved());
        done(failedReply());
    };
    RuleController controller{scopedPageId(QStringLiteral("rules")), calls};
    target = &controller;
    const Rule saved = floatOnDesktop(4);
    QVERIFY(daemonAnswers(controller, {saved}, true));
    const Rule draft = floatOnDesktop(3);
    controller.stageUserRules({saved, draft});
    QSignalSpy applied(&controller, &RuleController::applyResult);

    controller.asyncCommit();
    controller.renumberDesktops(firstOfFourRemoved());

    QTRY_COMPARE(applied.count(), 1);
    QVERIFY(!applied.first().at(0).toBool());
    QCOMPARE(*pushes, 2);
    QVERIFY(controller.isDirty());
    QVERIFY(controller.userRulesDirty());
    const QList<Rule> staged = controller.model()->rules();
    QCOMPARE(desktopOf(ruleWithId(staged, draft.id)), 1);
    QCOMPARE(desktopOf(ruleWithId(staged, saved.id)), 2);
}

/// Without a renumber, or with one that moves no rule, a save leaves the
/// page clean.
void TestRuleController::saveWithNoRenumberLeavesThePageClean()
{
    RuleController controller{scopedPageId(QStringLiteral("rules")), fakeDaemon({}, true)};
    QVERIFY(daemonAnswers(controller, {}, true));
    controller.stageUserRules({floatApp(QStringLiteral("z"))});
    QSignalSpy applied(&controller, &RuleController::applyResult);

    controller.asyncCommit();
    controller.renumberDesktops(firstOfFourRemoved());

    QTRY_COMPARE(applied.count(), 1);
    QVERIFY(applied.first().at(0).toBool());
    QVERIFY(!controller.isDirty());
}

/// The daemon moves its rules in a renumber while the page's save is on the
/// wire, and the daemon refuses the save. The page skipped that rulesChanged
/// during the save. It fetches the daemon's rules, finds its moved snapshot,
/// and raises no conflict.
void TestRuleController::rejectedSaveAfterTheDaemonsMoveComparesTheSets()
{
    const Rule saved = floatOnDesktop(3);
    RuleController controller{scopedPageId(QStringLiteral("rules")), fakeDaemon({floatOnDesktop(2, saved.id)}, false)};
    QVERIFY(daemonAnswers(controller, {saved}, true));
    controller.stageUserRules({saved, floatApp(QStringLiteral("z"))});
    QSignalSpy applied(&controller, &RuleController::applyResult);

    controller.asyncCommit();
    controller.renumberDesktops(firstOfFourRemoved());
    controller.reload();

    QTRY_COMPARE(applied.count(), 1);
    QVERIFY(!applied.first().at(0).toBool());
    QTRY_VERIFY(!controller.daemonChangedWhileDirty());
    QVERIFY(controller.isDirty());
    QCOMPARE(desktopOf(ruleWithId(controller.model()->rules(), saved.id)), 2);
}

/// The same as rejectedSaveAfterTheDaemonsMoveComparesTheSets, with a save
/// that fails on the wire. The rulesChanged that the page skipped can be the
/// daemon's own move, so the page fetches the rules and compares them.
void TestRuleController::failedSaveAfterTheDaemonsMoveComparesTheSets()
{
    const Rule saved = floatOnDesktop(3);
    RuleController::DaemonCalls calls = fakeDaemon({floatOnDesktop(2, saved.id)}, true);
    calls.setAllRules = [](const QString&, std::function<void(RuleController::DaemonReply)> done) {
        done(failedReply());
    };
    RuleController controller{scopedPageId(QStringLiteral("rules")), calls};
    QVERIFY(daemonAnswers(controller, {saved}, true));
    controller.stageUserRules({saved, floatApp(QStringLiteral("z"))});
    QSignalSpy applied(&controller, &RuleController::applyResult);

    controller.asyncCommit();
    controller.renumberDesktops(firstOfFourRemoved());
    controller.reload();

    QTRY_COMPARE(applied.count(), 1);
    QVERIFY(!applied.first().at(0).toBool());
    QTRY_VERIFY(!controller.daemonChangedWhileDirty());
    QVERIFY(controller.isDirty());
    QVERIFY(controller.daemonReachable());
    QCOMPARE(desktopOf(ruleWithId(controller.model()->rules(), saved.id)), 2);
}

/// The daemon answers whether it held the window rules with a blocking
/// call. A renumber that moves none of the page's rules does not ask.
void TestRuleController::renumberAsksTheDaemonOnlyWhenARuleNamesADesktop()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    int asked = 0;
    controller.setWindowRulesHeldProvider([&asked] {
        ++asked;
        return false;
    });
    const Rule saved = floatApp(QStringLiteral("a"));
    QVERIFY(daemonAnswers(controller, {saved}, true));
    controller.stageUserRules({saved, floatApp(QStringLiteral("z"))});

    controller.renumberDesktops(firstOfFourRemoved());
    QCOMPARE(asked, 0);
    QVERIFY(controller.isDirty());

    const Rule draft = floatOnDesktop(3);
    controller.stageUserRules({saved, draft});
    controller.renumberDesktops(firstOfFourRemoved());
    QCOMPARE(asked, 1);
    QCOMPARE(desktopOf(ruleWithId(controller.model()->rules(), draft.id)), 2);
}

/// The first fetch fails after the user staged an edit. The page cannot
/// compare its snapshot with the daemon's rules, so it raises the conflict
/// and keeps the edit.
void TestRuleController::failedFetchOnADirtyPageRaisesTheConflict()
{
    RuleController::DaemonCalls calls = fakeDaemon({}, true);
    calls.getAllRules = [](std::function<void(RuleController::DaemonReply)> done) {
        done(failedReply());
    };
    RuleController controller{scopedPageId(QStringLiteral("rules")), calls};
    const Rule draft = floatApp(QStringLiteral("z"));
    controller.stageUserRules({draft});
    QVERIFY(controller.isDirty());
    QVERIFY(!controller.daemonChangedWhileDirty());

    QTRY_VERIFY(controller.daemonChangedWhileDirty());
    QVERIFY(!controller.daemonReachable());
    QVERIFY(controller.isDirty());
    QVERIFY(!ruleWithId(controller.model()->rules(), draft.id).id.isNull());
}

void TestRuleController::storeBacked_commitsDirectlyWithThreeWayMergeAndZeroWireCalls()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString rulesPath = dir.filePath(QStringLiteral("rules.json"));

    const Rule baseRule = floatApp(QStringLiteral("base-app"));
    {
        RuleStore seed(rulesPath);
        QVERIFY(seed.setAllRules({baseRule}));
    }

    RuleStore store(rulesPath);
    store.load();
    RuleController controller{scopedPageId(QStringLiteral("rules")), &store};
    QVERIFY(controller.daemonReachable());
    QVERIFY(!controller.isDirty());
    QCOMPARE(controller.model()->rowCount(), 1);

    // Stage a new rule in the controller.
    const Rule localRule = floatApp(QStringLiteral("local-app"));
    controller.stageUserRules({baseRule, localRule});
    QVERIFY(controller.isDirty());

    // Concurrently, another process adds a rule directly to rules.json.
    const Rule externalRule = floatApp(QStringLiteral("external-app"));
    {
        RuleStore externalStore(rulesPath);
        externalStore.load();
        QVERIFY(externalStore.addRule(externalRule));
    }

    // Committing writes directly through RuleStore::commitAllRules() (locked +
    // 3-way merged) with zero D-Bus calls, preserving BOTH local and external rules.
    QSignalSpy applied(&controller, &RuleController::applyResult);
    // The file is complete when the page announces it.
    int written = 0;
    connect(&controller, &RuleController::filesWritten, &controller, [&] {
        ++written;
        RuleStore onDisk(rulesPath);
        onDisk.load();
        QCOMPARE(onDisk.ruleSet().rules().size(), 3);
    });
    controller.apply();
    QCOMPARE(written, 1);
    QCOMPARE(applied.count(), 1);
    QVERIFY(applied.first().at(0).toBool());
    QVERIFY(!controller.isDirty());

    QVERIFY(!ruleWithId(controller.model()->rules(), baseRule.id).id.isNull());
    QVERIFY(!ruleWithId(controller.model()->rules(), localRule.id).id.isNull());
    QVERIFY(!ruleWithId(controller.model()->rules(), externalRule.id).id.isNull());

    RuleStore verify(rulesPath);
    verify.load();
    QCOMPARE(verify.count(), 3);
}

void TestRuleController::storeBacked_reloadAndRevertDoNotDoubleLoad()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString rulesPath = dir.filePath(QStringLiteral("rules.json"));

    const Rule r1 = floatApp(QStringLiteral("app-one"));
    {
        RuleStore seed(rulesPath);
        QVERIFY(seed.setAllRules({r1}));
    }

    RuleStore store(rulesPath);
    store.load();
    RuleController controller{scopedPageId(QStringLiteral("rules")), &store};
    QCOMPARE(controller.model()->rowCount(), 1);
    QVERIFY(!controller.isDirty());

    // 1. Clean reload after an external rule addition must emit rulesLoaded
    // exactly once and never flip daemonChangedWhileDirty.
    const Rule r2 = floatApp(QStringLiteral("app-two"));
    {
        RuleStore external(rulesPath);
        external.load();
        QVERIFY(external.addRule(r2));
    }
    {
        QSignalSpy loadedSpy(&controller, &RuleController::rulesLoaded);
        QSignalSpy conflictSpy(&controller, &RuleController::daemonChangedWhileDirtyChanged);
        controller.reload();
        QCOMPARE(loadedSpy.count(), 1);
        QCOMPARE(conflictSpy.count(), 0);
        QCOMPARE(controller.model()->rowCount(), 2);
        QVERIFY(!controller.daemonChangedWhileDirty());
    }

    // 2. Dirty reload after another external addition raises the conflict flag
    // once without reloading or dropping staged edits.
    const Rule staged = floatApp(QStringLiteral("staged-app"));
    controller.stageUserRules({r1, r2, staged});
    QVERIFY(controller.isDirty());

    const Rule r3 = floatApp(QStringLiteral("app-three"));
    {
        RuleStore external(rulesPath);
        external.load();
        QVERIFY(external.addRule(r3));
    }
    {
        QSignalSpy loadedSpy(&controller, &RuleController::rulesLoaded);
        QSignalSpy conflictSpy(&controller, &RuleController::daemonChangedWhileDirtyChanged);
        controller.reload();
        QCOMPARE(loadedSpy.count(), 0);
        QCOMPARE(conflictSpy.count(), 1);
        QVERIFY(controller.daemonChangedWhileDirty());
        QVERIFY(controller.isDirty());
    }

    // 3. Explicit revert reloads once, emits revertFinished(true) once, and
    // clears daemonChangedWhileDirty cleanly without double-invoking loadFromStore().
    {
        QSignalSpy loadedSpy(&controller, &RuleController::rulesLoaded);
        QSignalSpy revertedSpy(&controller, &RuleController::revertFinished);
        QSignalSpy conflictSpy(&controller, &RuleController::daemonChangedWhileDirtyChanged);
        controller.revert();
        QCOMPARE(loadedSpy.count(), 1);
        QCOMPARE(revertedSpy.count(), 1);
        QCOMPARE(revertedSpy.first().first().toBool(), true);
        QCOMPARE(conflictSpy.count(), 1);
        QVERIFY(!controller.daemonChangedWhileDirty());
        QVERIFY(!controller.isDirty());
        QCOMPARE(controller.model()->rowCount(), 3);
    }
}

namespace {

bool writeFile(const QString& path, const QByteArray& content)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(content) == content.size();
}

QByteArray readFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

/// The ids of the rules in the file.
QSet<QUuid> idsInFile(const QString& path)
{
    const RuleStore store(path);
    QSet<QUuid> ids;
    for (const Rule& rule : store.ruleSet().rules()) {
        ids.insert(rule.id);
    }
    return ids;
}

} // namespace

/// The old settings are not converted yet. The save says that, and not that rules.json has a fault.
void TestRuleController::storeBacked_saveWaitsForTheConversion()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("rules.json"));
    RuleStore store(path);
    store.setSaveCondition([] {
        return false;
    });
    RuleController controller{scopedPageId(QStringLiteral("rules")), &store};
    controller.stageUserRules({floatApp(QStringLiteral("local-app"))});
    QSignalSpy applied(&controller, &RuleController::applyResult);
    controller.apply();
    QCOMPARE(applied.count(), 1);
    QVERIFY(!applied.first().at(0).toBool());
    QCOMPARE(applied.first().at(1).toString(),
             QStringLiteral("Your old settings could not be converted yet. Log out and log in again to try again."));
    QVERIFY(controller.isDirty());
    QVERIFY(!QFile::exists(path));
}

/// With rules.json broken, no save says that it worked, and the file stays as
/// it is. After the repair, the same save works.
void TestRuleController::storeBacked_brokenFileRefusesEachSave()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("rules.json"));
    const Rule base = floatApp(QStringLiteral("base-app"));
    const Rule local = floatApp(QStringLiteral("local-app"));
    RuleStore store(path);
    QVERIFY(store.setAllRules({base}));
    RuleController controller{scopedPageId(QStringLiteral("rules")), &store};
    controller.stageUserRules({base, local});
    const QByteArray good = readFile(path);
    const QByteArray broken = QByteArrayLiteral("{ broken user edit");
    QVERIFY(writeFile(path, broken));

    QSignalSpy applied(&controller, &RuleController::applyResult);
    for (int i = 0; i < 3; ++i) {
        controller.apply();
        QCOMPARE(applied.count(), i + 1);
        QVERIFY(!applied.at(i).at(0).toBool());
        QVERIFY(controller.isDirty());
        QCOMPARE(controller.model()->rowCount(), 2);
        QCOMPARE(readFile(path), broken);
    }

    // The page asks for the rules while the file is broken, which counts as a
    // conflict. It is over when the file has the same rules again.
    controller.reload();
    QVERIFY(controller.daemonChangedWhileDirty());
    // The message names the cause, not the conflict.
    controller.apply();
    QVERIFY(!applied.last().at(0).toBool());
    QVERIFY(applied.last().at(1).toString().contains(QLatin1String("rules.json")));
    QVERIFY(writeFile(path, good));
    controller.apply();
    QVERIFY(applied.last().at(0).toBool());
    QVERIFY(!controller.daemonChangedWhileDirty());
    QVERIFY(!controller.isDirty());
    QCOMPARE(idsInFile(path), QSet<QUuid>({base.id, local.id}));
}

void TestRuleController::storeBacked_refusedSaveKeepsTheRulesOfAnotherProcess_data()
{
    QTest::addColumn<bool>("watched");
    QTest::newRow("the watcher loads the file") << true;
    QTest::newRow("no load before the next save") << false;
}

/// Another process adds a rule and the save is refused. The page warns when
/// the watcher loads the file, and the next save never deletes the rule.
void TestRuleController::storeBacked_refusedSaveKeepsTheRulesOfAnotherProcess()
{
    QFETCH(bool, watched);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("rules.json"));
    const Rule base = floatApp(QStringLiteral("base-app"));
    const Rule local = floatApp(QStringLiteral("local-app"));
    const Rule external = floatApp(QStringLiteral("external-app"));
    RuleStore store(path);
    QVERIFY(store.setAllRules({base}));
    RuleController controller{scopedPageId(QStringLiteral("rules")), &store};
    controller.stageUserRules({base, local});
    {
        RuleStore other(path);
        QVERIFY(other.addRule(external));
    }

    // A directory in the place of the lock file refuses the save.
    const QString lock = path + QStringLiteral(".lock");
    QFile::remove(lock);
    QVERIFY(QDir().mkpath(lock));
    QSignalSpy applied(&controller, &RuleController::applyResult);
    controller.apply();
    QVERIFY(!applied.last().at(0).toBool());
    QVERIFY(controller.isDirty());
    QVERIFY(QDir().rmdir(lock));

    if (watched) {
        store.load();
        QVERIFY(controller.daemonChangedWhileDirty());
        controller.apply();
        QVERIFY(!applied.last().at(0).toBool());
        QCOMPARE(idsInFile(path), QSet<QUuid>({base.id, external.id}));
        return;
    }
    controller.apply();
    QVERIFY(applied.last().at(0).toBool());
    QCOMPARE(idsInFile(path), QSet<QUuid>({base.id, local.id, external.id}));
    QCOMPARE(controller.model()->rowCount(), 3);
}

/// The repaired file has a rule that the page does not know. The next save
/// warns and does not delete it.
void TestRuleController::storeBacked_repairedFileWithOtherRulesWarns()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("rules.json"));
    const Rule base = floatApp(QStringLiteral("base-app"));
    const Rule external = floatApp(QStringLiteral("external-app"));
    RuleStore store(path);
    QVERIFY(store.setAllRules({base}));
    RuleController controller{scopedPageId(QStringLiteral("rules")), &store};
    controller.stageUserRules({base, floatApp(QStringLiteral("local-app"))});
    QVERIFY(writeFile(path, QByteArrayLiteral("{ broken user edit")));
    QSignalSpy applied(&controller, &RuleController::applyResult);
    controller.apply();
    QVERIFY(!applied.last().at(0).toBool());

    QVERIFY(QFile::remove(path));
    {
        RuleStore other(path);
        QVERIFY(other.setAllRules({base, external}));
    }
    // Also "Save anyway" warns first, because the page did not show this rule.
    controller.asyncCommit(true);
    QVERIFY(!applied.last().at(0).toBool());
    QVERIFY(controller.daemonChangedWhileDirty());
    QVERIFY(controller.isDirty());
    QCOMPARE(idsInFile(path), QSet<QUuid>({base.id, external.id}));
    controller.apply();
    QVERIFY(!applied.last().at(0).toBool());
    QCOMPARE(idsInFile(path), QSet<QUuid>({base.id, external.id}));
    // The user saw the warning, and overwrites.
    controller.asyncCommit(true);
    QVERIFY(applied.last().at(0).toBool());
    QVERIFY(!idsInFile(path).contains(external.id));
}

/// The page warned about a rule before the file broke. After a repair with the
/// same rules, "Save anyway" works at the first click.
void TestRuleController::storeBacked_repairedFileWithKnownRulesIsOverwritten()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("rules.json"));
    const Rule base = floatApp(QStringLiteral("base-app"));
    const Rule local = floatApp(QStringLiteral("local-app"));
    RuleStore store(path);
    QVERIFY(store.setAllRules({base}));
    RuleController controller{scopedPageId(QStringLiteral("rules")), &store};
    controller.stageUserRules({base, local});
    {
        RuleStore other(path);
        QVERIFY(other.addRule(floatApp(QStringLiteral("external-app"))));
    }
    store.load();
    QVERIFY(controller.daemonChangedWhileDirty());

    const QByteArray good = readFile(path);
    QVERIFY(writeFile(path, QByteArrayLiteral("{ broken user edit")));
    QSignalSpy applied(&controller, &RuleController::applyResult);
    controller.asyncCommit(true);
    QVERIFY(!applied.last().at(0).toBool());
    QVERIFY(store.loadFailed());
    QVERIFY(writeFile(path, good));
    controller.asyncCommit(true);
    QVERIFY(applied.last().at(0).toBool());
    QCOMPARE(idsInFile(path), QSet<QUuid>({base.id, local.id}));
}

namespace {

class FakeRulesIpcTarget : public QObject, protected PhosphorIpc::IpcCallContext
{
    Q_OBJECT
public:
    QJsonArray rulesArray;

    Q_INVOKABLE QJsonValue list()
    {
        return rulesArray;
    }

    void emitChanged()
    {
        Q_EMIT changed(QJsonObject{{QStringLiteral("revision"), ++m_rev},
                                   {QStringLiteral("changed"), QJsonArray{}},
                                   {QStringLiteral("removed"), QJsonArray{}},
                                   {QStringLiteral("persisted"), true}});
    }

Q_SIGNALS:
    void changed(const QJsonObject& change);

private:
    qint64 m_rev = 0;
};

struct RulesIpcServer
{
    QTemporaryDir dir;
    QString socketPath;
    FakeRulesIpcTarget rules;
    std::unique_ptr<PhosphorIpc::IpcRouter> router;

    RulesIpcServer()
    {
        if (dir.isValid()) {
            socketPath = dir.filePath(QStringLiteral("rules.sock"));
        }
        QObject::connect(&rules, &FakeRulesIpcTarget::changed, &rules, [this](const QJsonObject& payload) {
            if (router) {
                router->broadcastEvent(QString(PhosphorPlacementIpc::Target::Rules),
                                       QString(PhosphorPlacementIpc::Event::Changed), {payload});
            }
        });
    }

    ~RulesIpcServer()
    {
        stop();
    }

    [[nodiscard]] bool start()
    {
        if (!dir.isValid() || socketPath.isEmpty()) {
            return false;
        }
        router = std::make_unique<PhosphorIpc::IpcRouter>();
        if (!router->registerTarget(QString(PhosphorPlacementIpc::Target::Rules), &rules)
            || !router->start(socketPath)) {
            router.reset();
            return false;
        }
        return true;
    }

    void stop()
    {
        if (router) {
            router->stop();
            router.reset();
        }
    }
};

} // namespace

/// IPC-backed RuleController loads via `rules.list`, reacts to `rules.changed`
/// (reloading when clean, flagging conflict when dirty), reverts cleanly, and
/// tracks disconnect/reconnect.
void TestRuleController::ipcBacked_listsReactsToChangesAndReconnects()
{
    RulesIpcServer server;
    const Rule r1 = floatApp(QStringLiteral("ipc-app-1"));
    const Rule r2 = floatApp(QStringLiteral("ipc-app-2"));
    server.rules.rulesArray = QJsonArray{r1.toJson()};
    QVERIFY(server.start());

    PlacementIpcClient ipc(server.socketPath);
    RuleController controller{scopedPageId(QStringLiteral("rules")), RuleController::DaemonCalls{}, nullptr, &ipc};
    QVERIFY(!controller.daemonReachable());

    ipc.start();
    QTRY_VERIFY(controller.daemonReachable());
    QTRY_COMPARE(controller.model()->rowCount(), 1);
    QCOMPARE(controller.model()->rules().first().id, r1.id);

    // Live rules.changed while clean reloads the new rule set.
    server.rules.rulesArray = QJsonArray{r1.toJson(), r2.toJson()};
    server.rules.emitChanged();
    QTRY_COMPARE(controller.model()->rowCount(), 2);
    QVERIFY(!controller.daemonChangedWhileDirty());

    // While dirty, a foreign rules.changed raises daemonChangedWhileDirty
    // without stomping the staged edit.
    const Rule staged = floatApp(QStringLiteral("staged-ipc"));
    controller.stageUserRules({r1, r2, staged});
    QVERIFY(controller.isDirty());

    const Rule r3 = floatApp(QStringLiteral("ipc-app-3"));
    server.rules.rulesArray = QJsonArray{r1.toJson(), r2.toJson(), r3.toJson()};
    server.rules.emitChanged();
    QTRY_VERIFY(controller.daemonChangedWhileDirty());
    QVERIFY(!ruleWithId(controller.model()->rules(), staged.id).id.isNull());

    // revert() fetches the authoritative IPC rule set and clears dirty + conflict.
    QSignalSpy revertSpy(&controller, &RuleController::revertFinished);
    controller.revert();
    QTRY_COMPARE(revertSpy.count(), 1);
    QVERIFY(revertSpy.first().first().toBool());
    QVERIFY(!controller.isDirty());
    QVERIFY(!controller.daemonChangedWhileDirty());
    QCOMPARE(controller.model()->rowCount(), 3);
    QVERIFY(!ruleWithId(controller.model()->rules(), r3.id).id.isNull());

    // Committing without a local RuleStore or custom push seam fails as
    // unsupported without falsely marking the connected IPC service unreachable.
    controller.stageUserRules({r1, r2, r3, staged});
    QVERIFY(controller.isDirty());
    QSignalSpy applySpy(&controller, &RuleController::applyResult);
    controller.asyncCommit();
    QTRY_COMPARE(applySpy.count(), 1);
    QVERIFY(!applySpy.first().at(0).toBool());
    QVERIFY(applySpy.first().at(1).toString().contains(QLatin1String("RuleStore")));
    QVERIFY(controller.daemonReachable());
    QVERIFY(controller.isDirty());
    controller.revert();
    QTRY_COMPARE(revertSpy.count(), 2);
    QVERIFY(!controller.isDirty());

    // Disconnect flips daemonReachable false. Reconnect reloads.
    server.stop();
    QTRY_VERIFY(!controller.daemonReachable());
    server.rules.rulesArray = QJsonArray{r1.toJson()};
    QVERIFY(server.start());
    QTRY_VERIFY(controller.daemonReachable());
    QTRY_COMPARE(controller.model()->rowCount(), 1);
}

void TestRuleController::stageUserRulesMatchingSavedLeavesClean()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    QVERIFY(!controller.isDirty());
    QVERIFY(!controller.userRulesDirty());

    // Staging an empty user-rule set when saved rules are empty keeps the page
    // clean and emits no dirtyChanged signal.
    QSignalSpy dirtySpy(&controller, &RuleController::dirtyChanged);
    controller.stageUserRules({});
    QVERIFY(!controller.isDirty());
    QVERIFY(!controller.userRulesDirty());
    QCOMPARE(dirtySpy.count(), 0);

    // Staging a real rule dirties the controller; staging empty again returns
    // to the saved empty set and clears the dirty gate.
    Rule good;
    good.id = QUuid::createUuid();
    good.name = QStringLiteral("profile rule");
    good.match = MatchExpression::makeLeaf(Field::AppId, Operator::Equals, QStringLiteral("z"));
    RuleAction floatAction;
    floatAction.type = QString(ActionType::Float);
    good.actions = {floatAction};
    QVERIFY(good.isValid());

    controller.stageUserRules({good});
    QVERIFY(controller.isDirty());
    QVERIFY(controller.userRulesDirty());
    QCOMPARE(dirtySpy.count(), 1);

    controller.stageUserRules({});
    QVERIFY(!controller.isDirty());
    QVERIFY(!controller.userRulesDirty());
    QCOMPARE(dirtySpy.count(), 2);

    // Non-empty saved snapshot with a non-normalized priority (42): staging
    // the exact same user subset leaves the controller clean AND preserves 42
    // without renormalizing to 16.
    Rule savedCustom = good;
    savedCustom.priority = 42;
    controller.model()->setRules({savedCustom});
    controller.captureSavedSnapshot();
    QVERIFY(!controller.isDirty());

    dirtySpy.clear();
    controller.stageUserRules({savedCustom});
    QVERIFY(!controller.isDirty());
    QVERIFY(!controller.userRulesDirty());
    QCOMPARE(dirtySpy.count(), 0);
    QCOMPARE(controller.model()->rules().size(), 1);
    QCOMPARE(controller.model()->rules().at(0).priority, 42);

    // If a daemon/store change arrives while dirty (raising
    // daemonChangedWhileDirty), staging rules matching the pre-conflict
    // snapshot must preserve m_dirty so Save anyway and Discard keep working.
    QTemporaryDir storeDir;
    QVERIFY(storeDir.isValid());
    const QString rulesPath = storeDir.filePath(QStringLiteral("rules.json"));
    {
        RuleStore seed(rulesPath);
        QVERIFY(seed.setAllRules({savedCustom}));
    }
    RuleStore ruleStore(rulesPath);
    ruleStore.load();
    RuleController conflictCtrl(scopedPageId(QStringLiteral("rules")), &ruleStore);
    QVERIFY(!conflictCtrl.isDirty());
    QVERIFY(!conflictCtrl.daemonChangedWhileDirty());

    Rule localEdit = savedCustom;
    localEdit.name = QStringLiteral("local edit");
    conflictCtrl.stageUserRules({localEdit});
    QVERIFY(conflictCtrl.isDirty());

    Rule externalRule = savedCustom;
    externalRule.name = QStringLiteral("external edit");
    QVERIFY(ruleStore.setAllRules({externalRule}));
    QVERIFY(conflictCtrl.daemonChangedWhileDirty());
    QVERIFY(conflictCtrl.isDirty());

    conflictCtrl.stageUserRules({savedCustom});
    QVERIFY(conflictCtrl.daemonChangedWhileDirty());
    QVERIFY(conflictCtrl.isDirty());
    conflictCtrl.discard();
    QVERIFY(!conflictCtrl.isDirty());
    QVERIFY(!conflictCtrl.daemonChangedWhileDirty());
    QCOMPARE(conflictCtrl.model()->rules().at(0).name, QStringLiteral("external edit"));
}

void TestRuleController::defaultPriorityForRuleMatchesAddRuleFromJson()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};

    // Empty list: any new rule receives priority 16.
    QVariantMap appRule = controller.newRuleFromTemplate(QStringLiteral("floatApp"));
    QVariantMap appMatch = appRule.value(QStringLiteral("match")).toMap();
    appMatch[QStringLiteral("value")] = QStringLiteral("firefox");
    appRule[QStringLiteral("match")] = appMatch;
    const int expectedAppPrio = controller.defaultPriorityForRule(appRule);
    QCOMPARE(expectedAppPrio, 16);
    const QString appId = controller.addRuleFromJson(appRule);
    QVERIFY(!appId.isEmpty());
    QCOMPARE(controller.ruleJson(appId).value(QStringLiteral("priority")).toInt(), expectedAppPrio);

    // Adding a monitor rule inserts above the application rule (rank 2 -> 32).
    QVariantMap monRule = controller.newEmptyRule(QStringLiteral("monitor"));
    QVariantMap monMatch = monRule.value(QStringLiteral("match")).toMap();
    monMatch[QStringLiteral("value")] = QStringLiteral("DP-1");
    monRule[QStringLiteral("match")] = monMatch;
    monRule[QStringLiteral("actions")] = QVariantList{
        QVariantMap{{QStringLiteral("type"), QStringLiteral("lockContext")}, {QStringLiteral("value"), true}}};
    const int expectedMonPrio = controller.defaultPriorityForRule(monRule);
    QCOMPARE(expectedMonPrio, 32);
    const QString monId = controller.addRuleFromJson(monRule);
    QVERIFY(!monId.isEmpty());
    QCOMPARE(controller.ruleJson(monId).value(QStringLiteral("priority")).toInt(), expectedMonPrio);

    // With [monRule(32), appRule(16)], an incomplete monitor template carrying a
    // context action (layoutOnMonitor with empty screenId) lands at the bottom
    // of Monitor band (between monRule and appRule -> 32), NOT above monRule as
    // Advanced (which would be 48).
    QCOMPARE(controller.defaultPriorityForRule(controller.newRuleFromTemplate(QStringLiteral("layoutOnMonitor"))), 32);

    // Explicit user-chosen priorities are preserved verbatim and inserted at
    // top (42), middle (24), and bottom (8) without renormalizing neighbors.
    auto addCustom = [&](const QString& appName, int prio) -> QString {
        QVariantMap rule = controller.newRuleFromTemplate(QStringLiteral("floatApp"));
        QVariantMap match = rule.value(QStringLiteral("match")).toMap();
        match[QStringLiteral("value")] = appName;
        rule[QStringLiteral("match")] = match;
        rule[QStringLiteral("priority")] = prio;
        return controller.addRuleFromJson(rule, /*preservePriority=*/true);
    };

    const QString topId = addCustom(QStringLiteral("top-app"), 42);
    const QString midId = addCustom(QStringLiteral("mid-app"), 24);
    const QString botId = addCustom(QStringLiteral("bot-app"), 8);
    QVERIFY(!topId.isEmpty());
    QVERIFY(!midId.isEmpty());
    QVERIFY(!botId.isEmpty());

    const QList<Rule>& ordered = controller.model()->rules();
    QCOMPARE(ordered.size(), 5);
    QCOMPARE(ordered.at(0).id.toString(), topId);
    QCOMPARE(ordered.at(0).priority, 42);
    QCOMPARE(ordered.at(1).id.toString(), monId);
    QCOMPARE(ordered.at(1).priority, 32);
    QCOMPARE(ordered.at(2).id.toString(), midId);
    QCOMPARE(ordered.at(2).priority, 24);
    QCOMPARE(ordered.at(3).id.toString(), appId);
    QCOMPARE(ordered.at(3).priority, 16);
    QCOMPARE(ordered.at(4).id.toString(), botId);
    QCOMPARE(ordered.at(4).priority, 8);
}

void TestRuleController::invalidDraft_emitOnChangeAndSignalOrdering()
{
    RuleController controller{scopedPageId(QStringLiteral("rules"))};
    QVERIFY(!controller.hasInvalidDraft());
    QVERIFY(!controller.isDirty());
    QVERIFY(!controller.userRulesDirty());

    QSignalSpy invalidSpy(&controller, &RuleController::hasInvalidDraftChanged);
    QSignalSpy dirtySpy(&controller, &RuleController::dirtyChanged);

    bool observedInvalidOnSignal = false;
    bool observedDirtyOnSignal = false;
    bool observedUserDirtyOnSignal = false;
    connect(&controller, &RuleController::hasInvalidDraftChanged, &controller, [&] {
        observedInvalidOnSignal = controller.hasInvalidDraft();
        observedDirtyOnSignal = controller.isDirty();
        observedUserDirtyOnSignal = controller.userRulesDirty();
    });

    // Clearing when already clean emits nothing.
    controller.clearInvalidDraft();
    QCOMPARE(invalidSpy.count(), 0);
    QCOMPARE(dirtySpy.count(), 0);

    // Setting with empty ruleId when clean is a no-op.
    controller.setInvalidDraft(QString(), QStringLiteral("ignored"));
    QCOMPARE(invalidSpy.count(), 0);
    QCOMPARE(dirtySpy.count(), 0);
    QVERIFY(!controller.hasInvalidDraft());

    // First setInvalidDraft emits once and settles sibling state BEFORE emitting.
    const QString id1 = QUuid::createUuid().toString();
    controller.setInvalidDraft(id1, QStringLiteral("First error"));
    QCOMPARE(invalidSpy.count(), 1);
    QCOMPARE(dirtySpy.count(), 1);
    QVERIFY(observedInvalidOnSignal);
    QVERIFY(observedDirtyOnSignal);
    QVERIFY(observedUserDirtyOnSignal);

    // Second setInvalidDraft while already invalid emits neither signal again.
    const QString id2 = QUuid::createUuid().toString();
    controller.setInvalidDraft(id2, QStringLiteral("Second error"));
    QCOMPARE(invalidSpy.count(), 1);
    QCOMPARE(dirtySpy.count(), 1);
    QVERIFY(controller.hasInvalidDraft());
    QVERIFY(controller.isDirty());

    // setInvalidDraft("", ...) clears the active invalid draft and settles dirty BEFORE emitting.
    controller.setInvalidDraft(QString(), QStringLiteral("clear via empty id"));
    QCOMPARE(invalidSpy.count(), 2);
    QCOMPARE(dirtySpy.count(), 2);
    QVERIFY(!observedInvalidOnSignal);
    QVERIFY(!observedDirtyOnSignal);
    QVERIFY(!observedUserDirtyOnSignal);
    QVERIFY(!controller.hasInvalidDraft());
    QVERIFY(!controller.isDirty());
    QVERIFY(!controller.userRulesDirty());

    // Repeated clearInvalidDraft when clean emits nothing.
    controller.clearInvalidDraft();
    QCOMPARE(invalidSpy.count(), 2);
    QCOMPARE(dirtySpy.count(), 2);
}

void TestRuleController::invalidDraft_asyncCommitErrorReporting()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("rules.json"));
    const Rule r1 = floatApp(QStringLiteral("alpha"));
    {
        RuleStore seed(path);
        QVERIFY(seed.setAllRules({r1}));
    }
    RuleStore store(path);
    store.load();
    RuleController controller(scopedPageId(QStringLiteral("rules")), &store);
    QVERIFY(!controller.isDirty());

    QSignalSpy applySpy(&controller, &RuleController::applyResult);

    // Custom message on both force=false and force=true.
    controller.setInvalidDraft(r1.id.toString(), QStringLiteral("Complete the condition value."));
    controller.asyncCommit(false);
    QCOMPARE(applySpy.count(), 1);
    QCOMPARE(applySpy.at(0).at(0).toBool(), false);
    QCOMPARE(applySpy.at(0).at(1).toString(), QStringLiteral("Complete the condition value."));

    controller.asyncCommit(true);
    QCOMPARE(applySpy.count(), 2);
    QCOMPARE(applySpy.at(1).at(0).toBool(), false);
    QCOMPARE(applySpy.at(1).at(1).toString(), QStringLiteral("Complete the condition value."));

    // Empty message falls back to translated default for both force=false and force=true.
    controller.setInvalidDraft(r1.id.toString(), QString());
    controller.asyncCommit(false);
    QCOMPARE(applySpy.count(), 3);
    QCOMPARE(applySpy.at(2).at(0).toBool(), false);
    QVERIFY(!applySpy.at(2).at(1).toString().isEmpty());

    controller.asyncCommit(true);
    QCOMPARE(applySpy.count(), 4);
    QCOMPARE(applySpy.at(3).at(0).toBool(), false);
    QCOMPARE(applySpy.at(3).at(1).toString(), applySpy.at(2).at(1).toString());
}

void TestRuleController::invalidDraft_discardAndRevertClearAndFailedRevertPreserves()
{
    // 1. RuleStore-backed discard() clears invalid draft and settles state before signals.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("rules.json"));
    const Rule r1 = floatApp(QStringLiteral("store-app"));
    {
        RuleStore seed(path);
        QVERIFY(seed.setAllRules({r1}));
    }
    RuleStore store(path);
    store.load();
    RuleController storeCtrl(scopedPageId(QStringLiteral("rules")), &store);
    QVERIFY(!storeCtrl.isDirty());
    QVERIFY(!storeCtrl.hasInvalidDraft());

    storeCtrl.setInvalidDraft(r1.id.toString(), QStringLiteral("Broken edit"));
    QVERIFY(storeCtrl.hasInvalidDraft());
    QVERIFY(storeCtrl.isDirty());

    bool dirtyAtInvalidCleared = true;
    bool invalidAtLoaded = true;
    connect(&storeCtrl, &RuleController::hasInvalidDraftChanged, &storeCtrl, [&] {
        dirtyAtInvalidCleared = storeCtrl.isDirty();
    });
    connect(&storeCtrl, &RuleController::rulesLoaded, &storeCtrl, [&] {
        invalidAtLoaded = storeCtrl.hasInvalidDraft();
    });

    QSignalSpy discardSpy(&storeCtrl, &RuleController::discardResult);
    storeCtrl.discard();
    QCOMPARE(discardSpy.count(), 1);
    QVERIFY(discardSpy.first().at(0).toBool());
    QVERIFY(!storeCtrl.hasInvalidDraft());
    QVERIFY(!storeCtrl.isDirty());
    QVERIFY(!dirtyAtInvalidCleared);
    QVERIFY(!invalidAtLoaded);

    // 2. DaemonCalls-backed: failed revert preserves invalid draft, successful revert clears it.
    bool failNextFetch = false;
    const QList<Rule> daemonRules = {r1};
    RuleController::DaemonCalls calls;
    calls.getAllRules = [&](std::function<void(RuleController::DaemonReply)> done) {
        if (failNextFetch) {
            done(RuleController::DaemonReply{.ok = false,
                                             .payload = {},
                                             .accepted = false,
                                             .errorMessage = QStringLiteral("offline")});
            return;
        }
        done(answeredPayload(rulesJson(daemonRules)));
    };
    RuleController daemonCtrl(scopedPageId(QStringLiteral("rules")), std::move(calls));
    QTRY_COMPARE(daemonCtrl.model()->rowCount(), 1);
    QVERIFY(!daemonCtrl.isDirty());

    daemonCtrl.setInvalidDraft(r1.id.toString(), QStringLiteral("Invalid daemon draft"));
    QVERIFY(daemonCtrl.hasInvalidDraft());
    QVERIFY(daemonCtrl.isDirty());

    // Failed revert preserves both hasInvalidDraft and dirty.
    failNextFetch = true;
    QSignalSpy revertSpy(&daemonCtrl, &RuleController::revertFinished);
    QSignalSpy daemonDiscardSpy(&daemonCtrl, &RuleController::discardResult);
    daemonCtrl.discard();
    QTRY_COMPARE(revertSpy.count(), 1);
    QCOMPARE(revertSpy.first().at(0).toBool(), false);
    QCOMPARE(daemonDiscardSpy.count(), 1);
    QCOMPARE(daemonDiscardSpy.first().at(0).toBool(), false);
    QVERIFY(daemonCtrl.hasInvalidDraft());
    QVERIFY(daemonCtrl.isDirty());

    // Successful revert clears both with settled state visible inside signals.
    failNextFetch = false;
    bool daemonDirtyAtInvalidCleared = true;
    connect(&daemonCtrl, &RuleController::hasInvalidDraftChanged, &daemonCtrl, [&] {
        daemonDirtyAtInvalidCleared = daemonCtrl.isDirty();
    });
    daemonCtrl.discard();
    QTRY_COMPARE(revertSpy.count(), 2);
    QCOMPARE(revertSpy.at(1).at(0).toBool(), true);
    QCOMPARE(daemonDiscardSpy.count(), 2);
    QCOMPARE(daemonDiscardSpy.at(1).at(0).toBool(), true);
    QVERIFY(!daemonCtrl.hasInvalidDraft());
    QVERIFY(!daemonCtrl.isDirty());
    QVERIFY(!daemonDirtyAtInvalidCleared);
}

void TestRuleController::invalidDraft_externalReloadRaisesDaemonChangedWhileDirty()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("rules.json"));
    const Rule r1 = floatApp(QStringLiteral("initial"));
    {
        RuleStore seed(path);
        QVERIFY(seed.setAllRules({r1}));
    }
    RuleStore store(path);
    store.load();
    RuleController controller(scopedPageId(QStringLiteral("rules")), &store);
    QCOMPARE(controller.model()->rowCount(), 1);
    QVERIFY(!controller.isDirty());
    QVERIFY(!controller.daemonChangedWhileDirty());

    // Only an invalid draft is active (no staged model change yet).
    controller.setInvalidDraft(r1.id.toString(), QStringLiteral("Incomplete draft"));
    QVERIFY(controller.hasInvalidDraft());
    QVERIFY(controller.isDirty());

    // External store write arrives -> raises daemonChangedWhileDirty and keeps the draft.
    const Rule r2 = floatApp(QStringLiteral("external"));
    QVERIFY(store.setAllRules({r1, r2}));
    QVERIFY(controller.daemonChangedWhileDirty());
    QVERIFY(controller.hasInvalidDraft());
    QCOMPARE(controller.model()->rowCount(), 1);
}

void TestRuleController::invalidDraft_removeRuleNormalizedUuidAndNonMatching()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("rules.json"));
    const Rule savedRule = floatApp(QStringLiteral("saved-app"));
    {
        RuleStore seed(path);
        QVERIFY(seed.setAllRules({savedRule}));
    }
    RuleStore store(path);
    store.load();
    RuleController controller(scopedPageId(QStringLiteral("rules")), &store);
    QCOMPARE(controller.model()->rowCount(), 1);
    QVERIFY(!controller.isDirty());

    // Add a temporary unsaved rule (preserving existing priority so removing it
    // returns m_model.rules() == m_savedRules), mark it invalid using unbraced
    // uppercase UUID, then remove it using braced lowercase UUID: clears invalid
    // draft AND reconciles dirty -> false.
    QVariantMap extra = controller.newEmptyRule(QStringLiteral("application"));
    extra[QStringLiteral("actions")] = QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("float")}}};
    const QString extraBracedId = controller.addRuleFromJson(extra, /*preservePriority=*/true);
    QVERIFY(!extraBracedId.isEmpty());
    QVERIFY(controller.isDirty());

    const QString extraAltId = QUuid::fromString(extraBracedId).toString(QUuid::WithoutBraces).toUpper();
    QVERIFY(extraAltId != extraBracedId);
    controller.setInvalidDraft(extraAltId, QStringLiteral("Bad draft"));
    QVERIFY(controller.hasInvalidDraft());

    bool dirtyAtInvalidCleared = true;
    connect(&controller, &RuleController::hasInvalidDraftChanged, &controller, [&] {
        dirtyAtInvalidCleared = controller.isDirty();
    });
    QVERIFY(controller.removeRule(extraBracedId));
    QVERIFY(!controller.hasInvalidDraft());
    QVERIFY(!controller.isDirty());
    QVERIFY(!dirtyAtInvalidCleared);

    // Non-matching removeRule preserves the invalid draft on another rule.
    const QString otherId = controller.addRuleFromJson(extra);
    QVERIFY(!otherId.isEmpty());
    controller.setInvalidDraft(savedRule.id.toString(), QStringLiteral("Still invalid"));
    QVERIFY(controller.removeRule(otherId));
    QVERIFY(controller.hasInvalidDraft());
    QVERIFY(controller.isDirty());

    // Removing the saved rule (with unbraced UUID) clears the invalid draft and stays dirty
    // because the saved baseline still contains savedRule.
    const QString savedUnbraced = savedRule.id.toString(QUuid::WithoutBraces).toUpper();
    QVERIFY(controller.removeRule(savedUnbraced));
    QVERIFY(!controller.hasInvalidDraft());
    QVERIFY(controller.isDirty());
}

void TestRuleController::invalidDraft_stageUserRulesClearsInvalidDraft()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("rules.json"));
    const Rule r1 = floatApp(QStringLiteral("one"));
    {
        RuleStore seed(path);
        QVERIFY(seed.setAllRules({r1}));
    }
    RuleStore store(path);
    store.load();
    RuleController controller(scopedPageId(QStringLiteral("rules")), &store);
    QVERIFY(!controller.isDirty());

    // Staging rules equal to saved snapshot clears invalid draft and reconciles dirty -> false.
    controller.setInvalidDraft(r1.id.toString(), QStringLiteral("Incomplete"));
    QVERIFY(controller.hasInvalidDraft());
    QVERIFY(controller.isDirty());

    bool dirtyAtInvalidCleared = true;
    connect(&controller, &RuleController::hasInvalidDraftChanged, &controller, [&] {
        dirtyAtInvalidCleared = controller.isDirty();
    });
    QSignalSpy invalidSpy(&controller, &RuleController::hasInvalidDraftChanged);
    controller.stageUserRules({r1});
    QCOMPARE(invalidSpy.count(), 1);
    QVERIFY(!controller.hasInvalidDraft());
    QVERIFY(!controller.isDirty());
    QVERIFY(!dirtyAtInvalidCleared);

    // Staging rules that diverge from saved snapshot clears invalid draft and keeps dirty -> true.
    controller.setInvalidDraft(r1.id.toString(), QStringLiteral("Incomplete again"));
    QVERIFY(controller.hasInvalidDraft());
    const Rule r2 = floatApp(QStringLiteral("two"));
    dirtyAtInvalidCleared = false;
    controller.stageUserRules({r1, r2});
    QVERIFY(!controller.hasInvalidDraft());
    QVERIFY(controller.isDirty());
    QVERIFY(dirtyAtInvalidCleared);
}

void TestRuleController::invalidDraft_midFlightOnPushReplyPreservesDirtyAndInvalidDraft()
{
    const Rule r1 = floatApp(QStringLiteral("app-one"));
    std::function<void(RuleController::DaemonReply)> pendingPushReply;

    RuleController::DaemonCalls calls;
    calls.getAllRules = [&](std::function<void(RuleController::DaemonReply)> done) {
        done(answeredPayload(rulesJson({r1})));
    };
    calls.setAllRules = [&](const QString&, std::function<void(RuleController::DaemonReply)> done) {
        pendingPushReply = std::move(done);
    };

    RuleController controller(scopedPageId(QStringLiteral("rules")), std::move(calls));
    QTRY_COMPARE(controller.model()->rowCount(), 1);
    QVERIFY(!controller.isDirty());

    // Stage a valid edit and start an async push.
    QVariantMap edited = controller.ruleJson(r1.id.toString());
    edited[QStringLiteral("name")] = QStringLiteral("Renamed");
    QVERIFY(controller.updateRuleFromJson(edited));
    QVERIFY(controller.isDirty());

    QSignalSpy applySpy(&controller, &RuleController::applyResult);
    controller.asyncCommit(false);
    QVERIFY(pendingPushReply != nullptr);

    // While the push is in flight, an invalid draft starts in the editor.
    controller.setInvalidDraft(r1.id.toString(), QStringLiteral("Mid-flight invalid draft"));
    QVERIFY(controller.hasInvalidDraft());

    // The earlier push succeeds: onPushReply must preserve both dirty and hasInvalidDraft.
    auto replyFn = std::exchange(pendingPushReply, nullptr);
    replyFn(RuleController::DaemonReply{.ok = true, .payload = {}, .accepted = true, .errorMessage = {}});
    QCOMPARE(applySpy.count(), 1);
    QVERIFY(applySpy.first().at(0).toBool());
    QVERIFY(controller.hasInvalidDraft());
    QVERIFY(controller.isDirty());
}

void TestRuleController::invalidDraft_updateRuleFromJsonClearsWithoutDirtyDip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("rules.json"));
    const Rule r1 = floatApp(QStringLiteral("app-a"));
    const Rule r2 = floatApp(QStringLiteral("app-b"));
    {
        RuleStore seed(path);
        QVERIFY(seed.setAllRules({r1, r2}));
    }
    RuleStore store(path);
    store.load();
    RuleController controller(scopedPageId(QStringLiteral("rules")), &store);
    QCOMPARE(controller.model()->rowCount(), 2);
    QVERIFY(!controller.isDirty());

    // 1. Applied recovery clears matching invalid draft (even with alternate UUID formatting)
    //    WITHOUT dipping dirty true -> false -> true.
    const QString r1AltId = r1.id.toString(QUuid::WithoutBraces).toUpper();
    controller.setInvalidDraft(r1AltId, QStringLiteral("Invalid"));
    QVERIFY(controller.hasInvalidDraft());
    QVERIFY(controller.isDirty());

    QSignalSpy dirtySpy(&controller, &RuleController::dirtyChanged);
    QSignalSpy invalidSpy(&controller, &RuleController::hasInvalidDraftChanged);
    bool dirtyAtInvalidCleared = false;
    connect(&controller, &RuleController::hasInvalidDraftChanged, &controller, [&] {
        dirtyAtInvalidCleared = controller.isDirty();
    });

    // Updating a DIFFERENT rule must NOT clear r1's invalid draft.
    QVariantMap r2Edited = controller.ruleJson(r2.id.toString());
    r2Edited[QStringLiteral("name")] = QStringLiteral("App B Renamed");
    QVERIFY(controller.updateRuleFromJson(r2Edited));
    QVERIFY(controller.hasInvalidDraft());
    QCOMPARE(invalidSpy.count(), 0);
    QCOMPARE(dirtySpy.count(), 0);

    // Now update r1 with a valid edit -> clears invalid draft, keeps dirty true with ZERO dirtyChanged dip.
    QVariantMap r1Edited = controller.ruleJson(r1.id.toString());
    r1Edited[QStringLiteral("name")] = QStringLiteral("App A Fixed");
    QVERIFY(controller.updateRuleFromJson(r1Edited));
    QVERIFY(!controller.hasInvalidDraft());
    QVERIFY(controller.isDirty());
    QCOMPARE(invalidSpy.count(), 1);
    QVERIFY(dirtyAtInvalidCleared);
    QCOMPARE(dirtySpy.count(), 0);

    // 2. Unchanged recovery on an otherwise-clean controller clears invalid draft and reconciles dirty -> false.
    controller.captureSavedSnapshot();
    controller.revert();
    QVERIFY(!controller.isDirty());
    QVERIFY(!controller.hasInvalidDraft());

    controller.setInvalidDraft(r1AltId, QStringLiteral("Invalid before undo"));
    QVERIFY(controller.hasInvalidDraft());
    QVERIFY(controller.isDirty());

    dirtySpy.clear();
    invalidSpy.clear();
    dirtyAtInvalidCleared = true;
    const QVariantMap r1Unchanged = controller.ruleJson(r1.id.toString());
    QVERIFY(controller.updateRuleFromJson(r1Unchanged));
    QVERIFY(!controller.hasInvalidDraft());
    QVERIFY(!controller.isDirty());
    QCOMPARE(invalidSpy.count(), 1);
    QVERIFY(!dirtyAtInvalidCleared);
    QCOMPARE(dirtySpy.count(), 1);
}

void TestRuleController::invalidDraft_updateRuleFromJsonRestoresCleanWhenRevertedToSaved()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("rules.json"));
    Rule r1 = floatApp(QStringLiteral("app-alpha"));
    r1.name = QStringLiteral("Alpha");
    {
        RuleStore seed(path);
        QVERIFY(seed.setAllRules({r1}));
    }
    RuleStore store(path);
    store.load();
    RuleController controller(scopedPageId(QStringLiteral("rules")), &store);
    QCOMPARE(controller.model()->rowCount(), 1);
    QVERIFY(!controller.isDirty());
    QVERIFY(!controller.userRulesDirty());
    QVERIFY(!controller.hasInvalidDraft());

    // Edit Alpha -> Beta via Applied, then enter an invalid draft.
    QVariantMap beta = controller.ruleJson(r1.id.toString());
    beta[QStringLiteral("name")] = QStringLiteral("Beta");
    QVERIFY(controller.updateRuleFromJson(beta));
    QVERIFY(controller.isDirty());
    QVERIFY(controller.userRulesDirty());

    controller.setInvalidDraft(r1.id.toString(), QStringLiteral("Incomplete"));
    QVERIFY(controller.hasInvalidDraft());
    QVERIFY(controller.isDirty());

    // Staying modified (Beta -> Gamma via Applied) clears invalid draft with zero dirtyChanged dip.
    QSignalSpy dirtySpy(&controller, &RuleController::dirtyChanged);
    QSignalSpy invalidSpy(&controller, &RuleController::hasInvalidDraftChanged);
    bool dirtyAtInvalidCleared = false;
    connect(&controller, &RuleController::hasInvalidDraftChanged, &controller, [&] {
        dirtyAtInvalidCleared = controller.isDirty();
    });

    QVariantMap gamma = controller.ruleJson(r1.id.toString());
    gamma[QStringLiteral("name")] = QStringLiteral("Gamma");
    QVERIFY(controller.updateRuleFromJson(gamma));
    QVERIFY(!controller.hasInvalidDraft());
    QVERIFY(controller.isDirty());
    QVERIFY(controller.userRulesDirty());
    QCOMPARE(invalidSpy.count(), 1);
    QVERIFY(dirtyAtInvalidCleared);
    QCOMPARE(dirtySpy.count(), 0);

    // Re-enter invalid draft, then restore the saved value (Gamma -> Alpha via Applied):
    // must clear invalid draft and reconcile dirty + userRulesDirty back to false.
    controller.setInvalidDraft(r1.id.toString(), QStringLiteral("Incomplete again"));
    QVERIFY(controller.hasInvalidDraft());
    QVERIFY(controller.isDirty());

    dirtySpy.clear();
    invalidSpy.clear();
    dirtyAtInvalidCleared = true;
    QVariantMap alpha = controller.ruleJson(r1.id.toString());
    alpha[QStringLiteral("name")] = QStringLiteral("Alpha");
    QVERIFY(controller.updateRuleFromJson(alpha));
    QVERIFY(!controller.hasInvalidDraft());
    QVERIFY(!controller.isDirty());
    QVERIFY(!controller.userRulesDirty());
    QCOMPARE(invalidSpy.count(), 1);
    QVERIFY(!dirtyAtInvalidCleared);
    QCOMPARE(dirtySpy.count(), 1);
}

QTEST_MAIN(TestRuleController)

#include "test_rule_controller.moc"
