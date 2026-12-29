// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/WrongSetting.h>

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QString>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <algorithm>
#include <utility>

using PhosphorZones::AssignmentEntry;
using PhosphorZones::LayoutRegistry;

class TestAssignmentEntryAndQuickSlots : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
    }

    void assignmentEntry_losslessMultiModeSwitchingIncludingFourthMode()
    {
        const QString snapUuid = QUuid::createUuid().toString();
        const QString scrollUuid = QUuid::createUuid().toString();

        AssignmentEntry entry;
        entry.setPayload(QString(PhosphorLayout::ModeId::Snapping), snapUuid);
        entry.setPayload(QString(PhosphorLayout::ModeId::Autotile), QStringLiteral("bsp"));
        entry.setPayload(QString(PhosphorLayout::ModeId::Scrolling), scrollUuid);
        entry.setPayload(QStringLiteral("monocle"), QStringLiteral("focus"));
        entry.setModeId(QStringLiteral("monocle"));

        QCOMPARE(entry.effectiveModeId(), QStringLiteral("monocle"));
        QCOMPARE(entry.modeId, QStringLiteral("monocle"));
        QCOMPARE(entry.payloadFor(QStringLiteral("monocle")), QStringLiteral("focus"));
        QCOMPARE(entry.activeLayoutId(), QStringLiteral("monocle:focus"));
        QVERIFY(entry.isValid());

        // Switch through all built-in modes and back to monocle: every payload survives.
        entry = AssignmentEntry::fromLayoutId(QStringLiteral("autotile:dwindle"), entry);
        QCOMPARE(entry.mode, AssignmentEntry::Autotile);
        QCOMPARE(entry.effectiveModeId(), QStringLiteral("autotile"));
        QCOMPARE(entry.activeLayoutId(), QStringLiteral("autotile:dwindle"));
        QCOMPARE(entry.snappingLayout, snapUuid);
        QCOMPARE(entry.scrollingTemplateLayout, scrollUuid);
        QCOMPARE(entry.payloadFor(QStringLiteral("monocle")), QStringLiteral("focus"));

        entry = AssignmentEntry::fromLayoutId(QStringLiteral("scrolling:"), entry);
        QCOMPARE(entry.mode, AssignmentEntry::Scrolling);
        QCOMPARE(entry.effectiveModeId(), QStringLiteral("scrolling"));
        QCOMPARE(entry.activeLayoutId(), QStringLiteral("scrolling:"));
        QCOMPARE(entry.tilingAlgorithm, QStringLiteral("dwindle"));
        QCOMPARE(entry.payloadFor(QStringLiteral("monocle")), QStringLiteral("focus"));

        entry = AssignmentEntry::fromLayoutId(QStringLiteral("monocle:stacked"), entry);
        QCOMPARE(entry.effectiveModeId(), QStringLiteral("monocle"));
        QCOMPARE(entry.activeLayoutId(), QStringLiteral("monocle:stacked"));
        QCOMPARE(entry.snappingLayout, snapUuid);
        QCOMPARE(entry.tilingAlgorithm, QStringLiteral("dwindle"));
        QCOMPARE(entry.scrollingTemplateLayout, scrollUuid);

        // Bare 4th mode prefix produces empty payload but non-empty activeLayoutId().
        const AssignmentEntry bareMonocle = AssignmentEntry::fromLayoutId(QStringLiteral("monocle:"), entry);
        QCOMPARE(bareMonocle.effectiveModeId(), QStringLiteral("monocle"));
        QVERIFY(bareMonocle.payloadFor(QStringLiteral("monocle")).isEmpty());
        QCOMPARE(bareMonocle.activeLayoutId(), QStringLiteral("monocle:"));

        // Legacy scrolling impostor guard stays intact.
        const AssignmentEntry impostor = AssignmentEntry::fromLayoutId(QStringLiteral("scrolling:junk"));
        QCOMPARE(impostor.mode, AssignmentEntry::Snapping);
        QCOMPARE(impostor.effectiveModeId(), QStringLiteral("snapping"));
        QCOMPARE(impostor.snappingLayout, QStringLiteral("scrolling:junk"));

        // Explicit "snapping:<uuid>" prefix normalizes UUIDs and preserves opt-out tokens.
        const QUuid rawSnapUuid = QUuid::createUuid();
        const QString braceless = rawSnapUuid.toString(QUuid::WithoutBraces);
        const AssignmentEntry prefixedSnap =
            AssignmentEntry::fromLayoutId(QStringLiteral("snapping:") + braceless, entry);
        QCOMPARE(prefixedSnap.mode, AssignmentEntry::Snapping);
        QCOMPARE(prefixedSnap.effectiveModeId(), QStringLiteral("snapping"));
        QCOMPARE(prefixedSnap.snappingLayout, rawSnapUuid.toString());
        QCOMPARE(prefixedSnap.payloadFor(QStringLiteral("monocle")), QStringLiteral("stacked"));

        const AssignmentEntry prefixedSnapNone = AssignmentEntry::fromLayoutId(QStringLiteral("snapping:none"), entry);
        QCOMPARE(prefixedSnapNone.effectiveModeId(), QStringLiteral("snapping"));
        QCOMPARE(prefixedSnapNone.snappingLayout, QString(PhosphorZones::NoSnappingLayout));
    }

    void assignmentEntry_legacyDirectMutationCoherence()
    {
        const QString snapUuid = QUuid::createUuid().toString();

        // Aggregate initialization with legacy 4 fields works and equals generalized form.
        const AssignmentEntry legacy{AssignmentEntry::Autotile, snapUuid, QStringLiteral("master-stack"), QString()};

        AssignmentEntry generalized;
        generalized.setModeId(QStringLiteral("autotile"));
        generalized.setPayload(QStringLiteral("snapping"), snapUuid);
        generalized.setPayload(QStringLiteral("autotile"), QStringLiteral("master-stack"));

        QCOMPARE(legacy, generalized);
        QCOMPARE(legacy.effectiveModeId(), QStringLiteral("autotile"));
        QCOMPARE(legacy.payloadFor(QStringLiteral("snapping")), snapUuid);
        QCOMPARE(legacy.payloadFor(QStringLiteral("autotile")), QStringLiteral("master-stack"));

        // Direct legacy mutation on an already-synchronized entry is honored.
        AssignmentEntry mutated = generalized;
        mutated.mode = AssignmentEntry::Snapping;
        mutated.tilingAlgorithm.clear();
        QCOMPARE(mutated.effectiveModeId(), QStringLiteral("snapping"));
        QCOMPARE(mutated.activeLayoutId(), snapUuid);
        QVERIFY(mutated.payloadFor(QStringLiteral("autotile")).isEmpty());
        QVERIFY(!mutated.effectivePayloads().contains(QStringLiteral("autotile")));

        // Direct legacy mutation from a custom mode to Autotile or Scrolling is honored.
        AssignmentEntry customToLegacy;
        customToLegacy.setModeId(QStringLiteral("monocle"));
        QCOMPARE(customToLegacy.effectiveModeId(), QStringLiteral("monocle"));
        customToLegacy.mode = AssignmentEntry::Autotile;
        QCOMPARE(customToLegacy.effectiveModeId(), QStringLiteral("autotile"));
        customToLegacy.setModeId(QStringLiteral("monocle"));
        customToLegacy.mode = AssignmentEntry::Scrolling;
        QCOMPARE(customToLegacy.effectiveModeId(), QStringLiteral("scrolling"));

        // Invalid modeId and payloadByMode keys are rejected or ignored safely.
        AssignmentEntry invalidChecks;
        invalidChecks.setModeId(QStringLiteral("monocle"));
        invalidChecks.setModeId(QStringLiteral("BAD!"));
        QCOMPARE(invalidChecks.effectiveModeId(), QStringLiteral("monocle"));
        invalidChecks.setPayload(QStringLiteral("BAD!"), QStringLiteral("payload"));
        QVERIFY(invalidChecks.payloadByMode.isEmpty());

        AssignmentEntry corruptDirect;
        corruptDirect.mode = AssignmentEntry::Autotile;
        corruptDirect.modeId = QStringLiteral("INVALID_MODE");
        corruptDirect.payloadByMode.insert(QStringLiteral("BAD_KEY"), QStringLiteral("stale"));
        QCOMPARE(corruptDirect.effectiveModeId(), QStringLiteral("autotile"));
        QVERIFY(corruptDirect.effectivePayloads().isEmpty());
        QVERIFY(!corruptDirect.isValid());
    }

    void assignmentEntry_jsonRoundTripLegacyAndGeneralized()
    {
        const QString snapUuid = QUuid::createUuid().toString();
        const QString scrollUuid = QUuid::createUuid().toString();

        // 1. Legacy JSON format (integer mode + 3 legacy fields only)
        const QJsonObject legacyJson{
            {QStringLiteral("mode"), static_cast<int>(AssignmentEntry::Autotile)},
            {QStringLiteral("snappingLayout"), snapUuid},
            {QStringLiteral("tilingAlgorithm"), QStringLiteral("wide")},
            {QStringLiteral("scrollingTemplateLayout"), scrollUuid},
        };
        const AssignmentEntry fromLegacy = AssignmentEntry::fromJson(legacyJson);
        QCOMPARE(fromLegacy.mode, AssignmentEntry::Autotile);
        QCOMPARE(fromLegacy.effectiveModeId(), QStringLiteral("autotile"));
        QCOMPARE(fromLegacy.snappingLayout, snapUuid);
        QCOMPARE(fromLegacy.tilingAlgorithm, QStringLiteral("wide"));
        QCOMPARE(fromLegacy.scrollingTemplateLayout, scrollUuid);
        QCOMPARE(fromLegacy.payloadByMode.value(QStringLiteral("snapping")), snapUuid);
        QCOMPARE(fromLegacy.payloadByMode.value(QStringLiteral("autotile")), QStringLiteral("wide"));
        QCOMPARE(fromLegacy.payloadByMode.value(QStringLiteral("scrolling")), scrollUuid);

        // Built-in-only entries serialize identically to legacy JSON (no modeId or payloadByMode).
        const QJsonObject legacyOut = fromLegacy.toJson();
        QVERIFY(!legacyOut.contains(QStringLiteral("modeId")));
        QVERIFY(!legacyOut.contains(QStringLiteral("payloadByMode")));
        QCOMPARE(legacyOut, legacyJson);

        // 2. Generalized JSON format with a 4th mode ("monocle")
        const QJsonObject generalizedJson{
            {QStringLiteral("modeId"), QStringLiteral("monocle")},
            {QStringLiteral("payloadByMode"),
             QJsonObject{
                 {QStringLiteral("snapping"), snapUuid},
                 {QStringLiteral("autotile"), QStringLiteral("bsp")},
                 {QStringLiteral("scrolling"), scrollUuid},
                 {QStringLiteral("monocle"), QStringLiteral("single")},
             }},
        };
        const AssignmentEntry fromGeneralized = AssignmentEntry::fromJson(generalizedJson);
        QCOMPARE(fromGeneralized.effectiveModeId(), QStringLiteral("monocle"));
        QCOMPARE(fromGeneralized.payloadFor(QStringLiteral("monocle")), QStringLiteral("single"));
        QCOMPARE(fromGeneralized.snappingLayout, snapUuid);
        QCOMPARE(fromGeneralized.tilingAlgorithm, QStringLiteral("bsp"));
        QCOMPARE(fromGeneralized.scrollingTemplateLayout, scrollUuid);
        QCOMPARE(fromGeneralized.activeLayoutId(), QStringLiteral("monocle:single"));

        // 3. Round-trip toJson() -> fromJson() preserves all modes losslessly
        const QJsonObject serialized = fromGeneralized.toJson();
        QVERIFY(serialized.contains(QStringLiteral("modeId")));
        QVERIFY(serialized.contains(QStringLiteral("payloadByMode")));
        const AssignmentEntry roundTripped = AssignmentEntry::fromJson(serialized);
        QCOMPARE(roundTripped, fromGeneralized);
        QCOMPARE(roundTripped.effectiveModeId(), QStringLiteral("monocle"));
        QCOMPARE(roundTripped.payloadFor(QStringLiteral("monocle")), QStringLiteral("single"));
    }

    void layoutRegistry_quickSlotsArbitraryModeIdAndLegacyParity()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString rulesPath = tempDir.filePath(QStringLiteral("rules.json"));
        const QString layoutSubdir = QStringLiteral("phosphor-test/layouts");
        PhosphorRules::RuleStore store(rulesPath);
        LayoutRegistry registry(&store, layoutSubdir);
        registry.setLiveReload(false);
        registry.loadAssignments();

        auto* snapLayout = new PhosphorZones::Layout(QStringLiteral("Grid"));
        const QString snapUuid = snapLayout->id().toString();
        registry.addLayout(snapLayout);

        // Set slots via legacy enum overloads and string-keyed overloads (including a 4th mode).
        QSignalSpy spy(&registry, &LayoutRegistry::quickLayoutSlotsChanged);
        registry.setQuickLayoutSlot(AssignmentEntry::Snapping, 1, snapUuid);
        registry.setQuickLayoutSlot(AssignmentEntry::Autotile, 2, QStringLiteral("autotile:bsp"));
        registry.setQuickLayoutSlot(QStringLiteral("monocle"), 1, QStringLiteral("monocle:focus"));
        registry.setQuickLayoutSlot(QStringLiteral("monocle"), 4, QStringLiteral("monocle:centered"));
        QCOMPARE(spy.count(), 4);

        // Verify parity between enum and string getters.
        QCOMPARE(registry.quickLayoutSlot(AssignmentEntry::Snapping, 1), snapUuid);
        QCOMPARE(registry.quickLayoutSlot(QStringLiteral("snapping"), 1), snapUuid);
        QCOMPARE(registry.quickLayoutSlot(AssignmentEntry::Autotile, 2), QStringLiteral("autotile:bsp"));
        QCOMPARE(registry.quickLayoutSlot(QStringLiteral("autotile"), 2), QStringLiteral("autotile:bsp"));
        QCOMPARE(registry.quickLayoutSlot(QStringLiteral("monocle"), 1), QStringLiteral("monocle:focus"));
        QCOMPARE(registry.quickLayoutSlots(QStringLiteral("monocle")).value(4), QStringLiteral("monocle:centered"));

        // Invalid mode id is rejected cleanly without emitting a change signal.
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("Invalid mode id for quick layout slot")));
        registry.setQuickLayoutSlot(QStringLiteral("INVALID_MODE"), 1, QStringLiteral("foo"));
        QCOMPARE(spy.count(), 4);
        QVERIFY(registry.quickLayoutSlots(QStringLiteral("INVALID_MODE")).isEmpty());

        // Custom modes also reject "autotile:none" opt-out slots, matching WrongSetting::inQuickLayouts.
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("Rejecting the reserved opt-out id")));
        registry.setQuickLayoutSlot(QStringLiteral("monocle"), 1, QStringLiteral("autotile:none"));
        QCOMPARE(registry.quickLayoutSlot(QStringLiteral("monocle"), 1), QStringLiteral("monocle:focus"));
        QCOMPARE(spy.count(), 4);

        // quickLayoutSlotModes() returns deterministic sorted order.
        QCOMPARE(registry.quickLayoutSlotModes(),
                 (QStringList{QStringLiteral("autotile"), QStringLiteral("monocle"), QStringLiteral("snapping")}));

        // Fresh registry reloads all modes (including 4th mode) from quicklayouts.json.
        PhosphorRules::RuleStore store2(rulesPath);
        LayoutRegistry reloaded(&store2, layoutSubdir);
        reloaded.setLiveReload(false);
        reloaded.loadAssignments();
        QCOMPARE(reloaded.quickLayoutSlot(AssignmentEntry::Snapping, 1), snapUuid);
        QCOMPARE(reloaded.quickLayoutSlot(AssignmentEntry::Autotile, 2), QStringLiteral("autotile:bsp"));
        QCOMPARE(reloaded.quickLayoutSlot(QStringLiteral("monocle"), 1), QStringLiteral("monocle:focus"));
        QCOMPARE(reloaded.quickLayoutSlot(QStringLiteral("monocle"), 4), QStringLiteral("monocle:centered"));

        // 3-way merge across two registries preserves concurrent custom-mode edits.
        reloaded.setQuickLayoutSlot(QStringLiteral("monocle"), 5, QStringLiteral("monocle:wide"));
        registry.setQuickLayoutSlot(QStringLiteral("paper"), 1, QStringLiteral("paper:default"));

        PhosphorRules::RuleStore store3(rulesPath);
        LayoutRegistry merged(&store3, layoutSubdir);
        merged.setLiveReload(false);
        merged.loadAssignments();
        QCOMPARE(merged.quickLayoutSlot(QStringLiteral("monocle"), 1), QStringLiteral("monocle:focus"));
        QCOMPARE(merged.quickLayoutSlot(QStringLiteral("monocle"), 5), QStringLiteral("monocle:wide"));
        QCOMPARE(merged.quickLayoutSlot(QStringLiteral("paper"), 1), QStringLiteral("paper:default"));

        // Batch edits support custom modeId alongside enum modes, including designated initializers.
        const LayoutRegistry::QuickSlotEdit designatedAutotile{
            .slot = 1,
            .layoutId = QStringLiteral("autotile:dwindle"),
            .modeId = QStringLiteral("autotile"),
        };
        QCOMPARE(designatedAutotile.effectiveModeId(), QStringLiteral("autotile"));
        QVERIFY(merged.applyQuickLayoutSlotEdits({
            {AssignmentEntry::Snapping, 1, QString(), QStringLiteral("monocle")},
            {AssignmentEntry::Snapping, 2, QStringLiteral("paper:narrow"), QStringLiteral("paper")},
            designatedAutotile,
        }));
        QVERIFY(merged.quickLayoutSlot(QStringLiteral("monocle"), 1).isEmpty());
        QCOMPARE(merged.quickLayoutSlot(QStringLiteral("paper"), 2), QStringLiteral("paper:narrow"));
        QCOMPARE(merged.quickLayoutSlot(AssignmentEntry::Autotile, 1), QStringLiteral("autotile:dwindle"));

        // Clearing all slots of a custom mode removes it from quicklayouts.json cleanly.
        merged.setAllQuickLayoutSlots(QStringLiteral("paper"), {});
        QVERIFY(merged.quickLayoutSlots(QStringLiteral("paper")).isEmpty());

        const QString quickPath = tempDir.filePath(QStringLiteral("quicklayouts.json"));
        QFile quickFile(quickPath);
        QVERIFY(quickFile.open(QIODevice::ReadOnly));
        const QJsonObject diskJson = QJsonDocument::fromJson(quickFile.readAll()).object();
        quickFile.close();
        QVERIFY(!diskJson.contains(QStringLiteral("paper")));
        QVERIFY(diskJson.contains(QStringLiteral("monocle")));

        // Clearing a custom mode whose disk entry had a corrupt slot removes the mode key cleanly.
        {
            QTemporaryDir corruptDir;
            QVERIFY(corruptDir.isValid());
            PhosphorRules::RuleStore corruptStore(corruptDir.filePath(QStringLiteral("rules.json")));
            LayoutRegistry corruptReg(&corruptStore, layoutSubdir);
            corruptReg.setLiveReload(false);
            corruptReg.loadAssignments();
            corruptReg.setQuickLayoutSlot(QStringLiteral("monocle"), 1, QStringLiteral("monocle:focus"));

            const QString corruptQuickPath = corruptDir.filePath(QStringLiteral("quicklayouts.json"));
            QFile overwrite(corruptQuickPath);
            QVERIFY(overwrite.open(QIODevice::WriteOnly | QIODevice::Truncate));
            overwrite.write(
                QJsonDocument(QJsonObject{{QStringLiteral("monocle"), QJsonObject{{QStringLiteral("1"), 123}}}})
                    .toJson());
            overwrite.close();

            corruptReg.setAllQuickLayoutSlots(QStringLiteral("monocle"), {});
            QFile afterClear(corruptQuickPath);
            QVERIFY(afterClear.open(QIODevice::ReadOnly));
            const QJsonObject clearedDoc = QJsonDocument::fromJson(afterClear.readAll()).object();
            QVERIFY(!clearedDoc.contains(QStringLiteral("monocle")));
        }

        // WrongSetting::inQuickLayouts flags non-object custom modes and "<mode>:none" opt-out slots.
        using PhosphorZones::WrongSetting;
        const QList<WrongSetting> nonObjectWrong =
            WrongSetting::inQuickLayouts(QJsonObject{{QStringLiteral("monocle"), 5}});
        QCOMPARE(nonObjectWrong.size(), 1);
        QCOMPARE(nonObjectWrong.first().path, QStringList{QStringLiteral("monocle")});
        QCOMPARE(nonObjectWrong.first().expected, WrongSetting::Expected::Object);

        const QList<WrongSetting> optOutWrong = WrongSetting::inQuickLayouts(QJsonObject{
            {QStringLiteral("monocle"), QJsonObject{{QStringLiteral("1"), QStringLiteral("monocle:none")}}}});
        QCOMPARE(optOutWrong.size(), 1);
        QCOMPARE(optOutWrong.first().path, (QStringList{QStringLiteral("monocle"), QStringLiteral("1")}));
        QCOMPARE(optOutWrong.first().expected, WrongSetting::Expected::ValidValue);
    }

    void layoutRegistry_customModeRulesAssignmentAndOverwrite()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString rulesPath = tempDir.filePath(QStringLiteral("rules.json"));
        const QString layoutSubdir = QStringLiteral("phosphor-test/layouts");
        PhosphorRules::RuleStore store(rulesPath);
        LayoutRegistry registry(&store, layoutSubdir);
        registry.setLiveReload(false);
        registry.setDefaultLayoutIdProvider([]() {
            return QString(PhosphorZones::NoSnappingLayout);
        });
        registry.loadAssignments();

        auto* snapLayout = new PhosphorZones::Layout(QStringLiteral("Grid"));
        const QString snapUuid = snapLayout->id().toString();
        registry.addLayout(snapLayout);

        const QString screen = QStringLiteral("DP-1");

        // 1. Seed a custom "monocle" assignment with a dormant snappingLayout. Round-trip it through rules.json.
        AssignmentEntry monocleEntry;
        monocleEntry.setModeId(QStringLiteral("monocle"));
        monocleEntry.setPayload(QStringLiteral("snapping"), snapUuid);
        monocleEntry.setPayload(QStringLiteral("autotile"), QStringLiteral("bsp"));
        QVERIFY(registry.setAssignmentEntryDirect(screen, 1, QString(), monocleEntry));

        // Reload in a fresh registry so assignContext -> rules.json -> entryFromRuleMatchActions is exercised.
        PhosphorRules::RuleStore reloadStore(rulesPath);
        LayoutRegistry reloaded(&reloadStore, layoutSubdir);
        reloaded.setLiveReload(false);
        reloaded.setDefaultLayoutIdProvider([]() {
            return QString(PhosphorZones::NoSnappingLayout);
        });
        reloaded.loadAssignments();
        auto* reloadedSnap = PhosphorZones::Layout::fromJson(snapLayout->toJson());
        QVERIFY(reloadedSnap != nullptr);
        QCOMPARE(reloadedSnap->id(), snapLayout->id());
        reloaded.addLayout(reloadedSnap);

        const AssignmentEntry roundTripped = reloaded.assignmentEntryForScreen(screen, 1, QString());
        QCOMPARE(roundTripped.effectiveModeId(), QStringLiteral("monocle"));
        QCOMPARE(roundTripped.snappingLayout, snapUuid);
        QCOMPARE(roundTripped.tilingAlgorithm, QStringLiteral("bsp"));

        // layoutForScreen must return nullptr for "monocle" even with a dormant snappingLayout.
        QCOMPARE(reloaded.layoutForScreen(screen, 1, QString()), nullptr);

        // 2. assignLayout overwrites the seeded "monocle" entry cleanly to Snapping.
        QVERIFY(reloaded.assignLayout(screen, 1, QString(), reloadedSnap));
        QCOMPARE(reloaded.assignmentEntryForScreen(screen, 1, QString()).effectiveModeId(), QStringLiteral("snapping"));
        QCOMPARE(reloaded.layoutForScreen(screen, 1, QString()), reloadedSnap);

        // 3. Re-seed "monocle" and verify assignScrollingTemplate overwrites cleanly to Scrolling.
        QVERIFY(reloaded.setAssignmentEntryDirect(screen, 1, QString(), monocleEntry));
        QCOMPARE(reloaded.assignmentEntryForScreen(screen, 1, QString()).effectiveModeId(), QStringLiteral("monocle"));
        const QString templateUuid = QUuid::createUuid().toString();
        QVERIFY(reloaded.assignScrollingTemplate(screen, 1, QString(), templateUuid));
        const AssignmentEntry afterScroll = reloaded.assignmentEntryForScreen(screen, 1, QString());
        QCOMPARE(afterScroll.effectiveModeId(), QStringLiteral("scrolling"));
        QCOMPARE(afterScroll.scrollingTemplateLayout, templateUuid);

        // 4. assignLayoutById("monocle:focus") assigns custom mode instead of wiping the assignment.
        const QString screen2 = QStringLiteral("DP-2");
        QVERIFY(reloaded.assignLayoutById(screen2, 1, QString(), QStringLiteral("monocle:focus")));
        QVERIFY(reloaded.hasExplicitAssignment(screen2, 1, QString()));
        QCOMPARE(reloaded.assignmentEntryForScreen(screen2, 1, QString()).effectiveModeId(), QStringLiteral("monocle"));
    }

    void layoutRegistry_snappingPrefixAndProjectionNoOp()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString rulesPath = tempDir.filePath(QStringLiteral("rules.json"));
        const QString layoutSubdir = QStringLiteral("phosphor-test/layouts");
        PhosphorRules::RuleStore store(rulesPath);
        LayoutRegistry registry(&store, layoutSubdir);
        registry.setLiveReload(false);
        registry.setDefaultLayoutIdProvider([]() {
            return QString(PhosphorZones::NoSnappingLayout);
        });
        registry.loadAssignments();

        auto* snapLayout = new PhosphorZones::Layout(QStringLiteral("Columns"));
        const QString snapUuid = snapLayout->id().toString();
        registry.addLayout(snapLayout);

        const QString screen = QStringLiteral("DP-1");
        QSignalSpy assignedSpy(&registry, &LayoutRegistry::layoutAssigned);

        // 1. "snapping:<valid-uuid>" resolves to Layout* and emits it on layoutAssigned.
        QVERIFY(registry.assignLayoutById(screen, 1, QString(), QStringLiteral("snapping:") + snapUuid));
        QCOMPARE(assignedSpy.count(), 1);
        QCOMPARE(assignedSpy.constFirst().at(0).toString(), screen);
        QCOMPARE(assignedSpy.constFirst().at(1).toInt(), 1);
        QCOMPARE(assignedSpy.constFirst().at(2).value<PhosphorZones::Layout*>(), snapLayout);
        QCOMPARE(registry.layoutForScreen(screen, 1, QString()), snapLayout);

        // 2. "snapping:none" stores the opt-out token and emits nullptr.
        assignedSpy.clear();
        QVERIFY(registry.assignLayoutById(screen, 1, QString(), QStringLiteral("snapping:none")));
        QCOMPARE(assignedSpy.count(), 1);
        QCOMPARE(assignedSpy.constFirst().at(2).value<PhosphorZones::Layout*>(), nullptr);
        QVERIFY(registry.hasExplicitAssignment(screen, 1, QString()));
        QCOMPARE(registry.assignmentEntryForScreen(screen, 1, QString()).snappingLayout,
                 QString(PhosphorZones::NoSnappingLayout));

        // 3. "snapping:nonexistent" clears an existing assignment in assignLayoutById.
        QVERIFY(registry.assignLayoutById(screen, 1, QString(), snapUuid));
        QVERIFY(registry.hasExplicitAssignment(screen, 1, QString()));
        QVERIFY(registry.assignLayoutById(screen, 1, QString(), QStringLiteral("snapping:nonexistent")));
        QVERIFY(!registry.hasExplicitAssignment(screen, 1, QString()));

        // 4. Batch assignments skip "snapping:nonexistent" and accept "snapping:<valid-uuid>" with Layout* signal.
        assignedSpy.clear();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("Skipping non-existent layout")));
        registry.setAllScreenAssignments({
            {QStringLiteral("DP-3"), QStringLiteral("snapping:nonexistent")},
            {QStringLiteral("DP-4"), QStringLiteral("snapping:") + snapUuid},
        });
        QVERIFY(!registry.hasExplicitAssignment(QStringLiteral("DP-3"), 0, QString()));
        QVERIFY(registry.hasExplicitAssignment(QStringLiteral("DP-4"), 0, QString()));
        QCOMPARE(registry.layoutForScreen(QStringLiteral("DP-4"), 0, QString()), snapLayout);
        bool sawDp4Layout = false;
        for (const QList<QVariant>& args : std::as_const(assignedSpy)) {
            if (args.at(0).toString() == QStringLiteral("DP-4")
                && args.at(2).value<PhosphorZones::Layout*>() == snapLayout) {
                sawDp4Layout = true;
            }
        }
        QVERIFY(sawDp4Layout);

        // 5. assignContext repeat-call no-op and sibling preservation when entry carries a custom-mode payload.
        AssignmentEntry monocleWithPayload;
        monocleWithPayload.setModeId(QStringLiteral("monocle"));
        monocleWithPayload.setPayload(QStringLiteral("snapping"), snapUuid);
        monocleWithPayload.setPayload(QStringLiteral("autotile"), QStringLiteral("bsp"));
        monocleWithPayload.setPayload(QStringLiteral("monocle"), QStringLiteral("focus"));
        QVERIFY(registry.setAssignmentEntryDirect(screen, 2, QString(), monocleWithPayload));

        // Attach a lower-priority sibling exact-context rule with a snapping layout action.
        PhosphorRules::Rule sibling;
        sibling.id = QUuid::createUuid();
        sibling.name = QStringLiteral("Sibling");
        sibling.enabled = true;
        sibling.priority = 10;
        sibling.match = PhosphorEngineRules::ContextRuleBridge::makeContextMatch(screen, 2, QString());
        PhosphorRules::RuleAction siblingAction;
        siblingAction.type = QString(PhosphorEngineRules::ActionType::SetSnappingLayout);
        siblingAction.params.insert(PhosphorEngineRules::ActionParam::LayoutId, snapUuid);
        sibling.actions.append(siblingAction);

        QList<PhosphorRules::Rule> rulesWithSibling = store.ruleSet().rules();
        rulesWithSibling.append(sibling);
        store.setAllRules(rulesWithSibling);
        const QList<PhosphorRules::Rule> beforeRepeat = store.ruleSet().rules();

        QSignalSpy rulesSpy(&store, &PhosphorRules::RuleStore::rulesChanged);
        QSignalSpy saveAssignedSpy(&registry, &LayoutRegistry::layoutAssigned);
        QVERIFY(registry.saveAssignmentEntries({{screen, 2, QString(), monocleWithPayload, false}}));
        QCOMPARE(rulesSpy.count(), 0);
        QCOMPARE(saveAssignedSpy.count(), 0);
        QCOMPARE(store.ruleSet().rules(), beforeRepeat);

        // Updating a built-in field while still carrying the custom-mode payload keeps the sibling rule intact.
        monocleWithPayload.setPayload(QStringLiteral("autotile"), QStringLiteral("dwindle"));
        QVERIFY(registry.saveAssignmentEntries({{screen, 2, QString(), monocleWithPayload, false}}));
        const QList<PhosphorRules::Rule> afterUpdate = store.ruleSet().rules();
        const bool siblingPreserved = std::ranges::any_of(afterUpdate, [&sibling](const PhosphorRules::Rule& rule) {
            return rule.id == sibling.id && !rule.actions.isEmpty();
        });
        QVERIFY(siblingPreserved);
    }
};

QTEST_GUILESS_MAIN(TestAssignmentEntryAndQuickSlots)
#include "test_assignment_entry.moc"
