// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_rule_lookups.cpp
 * @brief The label functions behind the rule list's summaries.
 *
 * Each case pins how one lookup names an id from its data, and what it gives
 * back for an id it does not know.
 */

#include <QTest>

#include "placementsettingsnamespace.h"
#include "helpers/IsolatedConfigGuard.h"
#include "rules/rulelookups.h"

#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/Zone.h>

#include <memory>

using namespace PhosphorPlacementSettings;
using namespace PhosphorPlacementSettings::RuleLookups;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

QVariantMap row(std::initializer_list<std::pair<const char*, QVariant>> fields)
{
    QVariantMap map;
    for (const auto& [key, value] : fields) {
        map.insert(QString::fromLatin1(key), value);
    }
    return map;
}

} // namespace

class TestRuleLookups : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// A screen matches on its name or its screen id, with no regard to
    /// case, and shows its display label, or the id with no label.
    void screenLabel_matchesNameOrScreenId()
    {
        const QVariantList screens{
            row({{"name", QStringLiteral("DP-1")},
                 {"screenId", QStringLiteral("Dell:U27:123")},
                 {"displayLabel", QStringLiteral("Dell U27")}}),
            row({{"name", QStringLiteral("HDMI-A-1")}}),
        };
        QCOMPARE(screenLabel(screens, QStringLiteral("dp-1")), QStringLiteral("Dell U27"));
        QCOMPARE(screenLabel(screens, QStringLiteral("DELL:U27:123")), QStringLiteral("Dell U27"));
        QCOMPARE(screenLabel(screens, QStringLiteral("HDMI-A-1")), QStringLiteral("HDMI-A-1"));
        QCOMPARE(screenLabel(screens, QStringLiteral("gone")), QStringLiteral("gone"));
    }

    void activityLabel_matchesTheId()
    {
        const QVariantList activities{row({{"id", QStringLiteral("ABC")}, {"name", QStringLiteral("Work")}}),
                                      row({{"id", QStringLiteral("def")}})};
        QCOMPARE(activityLabel(activities, QStringLiteral("abc")), QStringLiteral("Work"));
        QCOMPARE(activityLabel(activities, QStringLiteral("def")), QStringLiteral("def"));
        QCOMPARE(activityLabel(activities, QStringLiteral("x")), QStringLiteral("x"));
    }

    /// Desktop numbers are 1-based. Out of range or not a number is empty.
    void virtualDesktopLabel_isOneBased()
    {
        const QStringList names{QStringLiteral("Main"), QStringLiteral("Chat")};
        QCOMPARE(virtualDesktopLabel(names, QStringLiteral("1")), QStringLiteral("Main"));
        QCOMPARE(virtualDesktopLabel(names, QStringLiteral("2")), QStringLiteral("Chat"));
        QCOMPARE(virtualDesktopLabel(names, QStringLiteral("0")), QString());
        QCOMPARE(virtualDesktopLabel(names, QStringLiteral("3")), QString());
        QCOMPARE(virtualDesktopLabel(names, QStringLiteral("two")), QString());
    }

    /// A layout shows its displayName. An algorithm token is tried with the
    /// autotile prefix first, then bare.
    void layoutAndAlgorithmLabels()
    {
        const QVariantList layouts{
            row({{"id", QStringLiteral("{1}")}, {"displayName", QStringLiteral("Columns")}}),
            row({{"id", QStringLiteral("autotile:bsp")}, {"displayName", QStringLiteral("BSP")}}),
            row({{"id", QStringLiteral("spiral")}, {"displayName", QStringLiteral("Spiral")}}),
            row({{"id", QStringLiteral("{2}")}, {"name", QStringLiteral("No display name")}}),
        };
        QCOMPARE(layoutLabel(layouts, QStringLiteral("{1}")), QStringLiteral("Columns"));
        QCOMPARE(layoutLabel(layouts, QStringLiteral("{2}")), QStringLiteral("{2}"));
        QCOMPARE(layoutLabel(layouts, QStringLiteral("{3}")), QStringLiteral("{3}"));
        QCOMPARE(tilingAlgorithmLabel(layouts, QStringLiteral("bsp")), QStringLiteral("BSP"));
        QCOMPARE(tilingAlgorithmLabel(layouts, QStringLiteral("spiral")), QStringLiteral("Spiral"));
        QCOMPARE(tilingAlgorithmLabel(layouts, QStringLiteral("grid")), QStringLiteral("grid"));
    }

    void zoneLabel_matchesTheOptionId()
    {
        const QVariantList options{row({{"id", QStringLiteral("{AB}")}, {"displayName", QStringLiteral("Grid — 1")}})};
        QCOMPARE(zoneLabel(options, QStringLiteral("{ab}")), QStringLiteral("Grid — 1"));
        QCOMPARE(zoneLabel(options, QStringLiteral("{cd}")), QStringLiteral("{cd}"));
        QCOMPARE(zoneLabel(options, QString()), QString());
    }

    /// Trimmed, deduplicated on the case-folded name with the first spelling
    /// kept, no empty or too long name, in locale order. The names differ in
    /// their first letter, so the order is the same in every locale, the C
    /// locale of a CI container included.
    void zoneNames_areDistinctAndSorted()
    {
        auto first = std::make_unique<PhosphorZones::Layout>(QStringLiteral("First"));
        auto second = std::make_unique<PhosphorZones::Layout>(QStringLiteral("Second"));
        const auto addZone = [](PhosphorZones::Layout& layout, const QString& name) {
            auto* zone = new PhosphorZones::Zone(&layout);
            zone->setName(name);
            layout.addZone(zone);
        };
        addZone(*first, QStringLiteral(" Main "));
        addZone(*first, QStringLiteral("Browser"));
        addZone(*first, QString());
        addZone(*second, QStringLiteral("MAIN"));
        addZone(*second, QStringLiteral("Aside"));
        addZone(*second, QString(PhosphorEngineRules::MaxZoneNameLength + 1, QLatin1Char('z')));
        QCOMPARE(zoneNames({first.get(), nullptr, second.get()}),
                 (QStringList{QStringLiteral("Aside"), QStringLiteral("Browser"), QStringLiteral("Main")}));
    }

    /// "Section · Event", the event alone in a section with no label, and
    /// empty for a path no section lists as an event.
    void animationEventLabel_composesSectionAndEvent()
    {
        const QVariantList sections{
            row({{"label", QStringLiteral("Window")},
                 {"paths",
                  QVariantList{row({{"path", QStringLiteral("window")}, {"isCategory", true}}),
                               row({{"path", QStringLiteral("window.open")}, {"label", QStringLiteral("Open")}})}}}),
            row({{"paths",
                  QVariantList{row({{"path", QStringLiteral("osd.show")}, {"label", QStringLiteral("Show")}}),
                               row({{"path", QStringLiteral("osd.hide")}})}}}),
        };
        QCOMPARE(animationEventLabel(sections, QStringLiteral("window.open")), QStringLiteral("Window · Open"));
        QCOMPARE(animationEventLabel(sections, QStringLiteral("osd.show")), QStringLiteral("Show"));
        QCOMPARE(animationEventLabel(sections, QStringLiteral("osd.hide")), QStringLiteral("osd.hide"));
        QCOMPARE(animationEventLabel(sections, QStringLiteral("window")), QString());
        QCOMPARE(animationEventLabel(sections, QStringLiteral("gone")), QString());
        QCOMPARE(animationEventLabel(sections, QString()), QString());
    }

    /// The daemon's level-1 default: nothing while suppressed, the default
    /// layout while snapping is on (a missing layout reads as none, the
    /// no-layout word passes), else the default algorithm while autotiling.
    void defaultAssignment_followsTheDaemonDefault()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        const QUuid known = QUuid::createUuid();
        const auto exists = [known](const QUuid& id) {
            return id == known;
        };

        settings.setSuppressDefaultLayoutAssignment(true);
        settings.setSnappingEnabled(true);
        QCOMPARE(defaultAssignment(settings, exists).mode, PhosphorZones::AssignmentEntry().mode);
        QVERIFY(defaultAssignment(settings, exists).snappingLayout.isEmpty());

        settings.setSuppressDefaultLayoutAssignment(false);
        settings.setDefaultLayoutId(known.toString());
        PhosphorZones::AssignmentEntry entry = defaultAssignment(settings, exists);
        QCOMPARE(entry.mode, PhosphorZones::AssignmentEntry::Snapping);
        QCOMPARE(entry.snappingLayout, known.toString());

        settings.setDefaultLayoutId(QUuid::createUuid().toString());
        QVERIFY(defaultAssignment(settings, exists).snappingLayout.isEmpty());
        QVERIFY(defaultAssignment(settings, {}).snappingLayout.isEmpty());
        settings.setDefaultLayoutId(PhosphorZones::NoSnappingLayout);
        QCOMPARE(defaultAssignment(settings, exists).snappingLayout, QString(PhosphorZones::NoSnappingLayout));

        settings.setSnappingEnabled(false);
        settings.setAutotileEnabled(true);
        settings.setDefaultAutotileAlgorithm(QStringLiteral("bsp"));
        entry = defaultAssignment(settings, exists);
        QCOMPARE(entry.mode, PhosphorZones::AssignmentEntry::Autotile);
        QCOMPARE(entry.tilingAlgorithm, QStringLiteral("bsp"));

        settings.setAutotileEnabled(false);
        QVERIFY(defaultAssignment(settings, exists).tilingAlgorithm.isEmpty());
    }
};

QTEST_MAIN(TestRuleLookups)
#include "test_rule_lookups.moc"
