// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "rulelookups.h"

#include "placementi18n.h"

#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/Zone.h>

#include <QSet>
#include <QVariantMap>

#include <algorithm>

namespace PhosphorPlacementSettings::RuleLookups {

QString screenLabel(const QVariantList& screens, const QString& screenId)
{
    for (const QVariant& sv : screens) {
        const QVariantMap m = sv.toMap();
        // Match against `name` (the connector / virtual-screen id) or
        // `screenId` (the daemon-stable screen identifier). The screen
        // payload built by `screenInfoListToVariantList` never emits an
        // `id` key. Case is ignored, as the rule engine's Equals and the
        // editor's picker ignore it, so all three agree on a hand-edited id.
        if (m.value(QStringLiteral("name")).toString().compare(screenId, Qt::CaseInsensitive) == 0
            || m.value(QStringLiteral("screenId")).toString().compare(screenId, Qt::CaseInsensitive) == 0) {
            const QString label = m.value(QStringLiteral("displayLabel")).toString();
            return label.isEmpty() ? screenId : label;
        }
    }
    return screenId;
}

QString activityLabel(const QVariantList& activities, const QString& activityId)
{
    for (const QVariant& av : activities) {
        const QVariantMap m = av.toMap();
        // Case ignored for the same reason as the screen label.
        if (m.value(QStringLiteral("id")).toString().compare(activityId, Qt::CaseInsensitive) == 0) {
            const QString name = m.value(QStringLiteral("name")).toString();
            return name.isEmpty() ? activityId : name;
        }
    }
    return activityId;
}

QString virtualDesktopLabel(const QStringList& names, const QString& desktopNumber)
{
    // Desktop numbers are 1-based, and the names list is 0-indexed.
    bool ok = false;
    const int num = desktopNumber.toInt(&ok);
    if (ok && num >= 1 && num <= names.size()) {
        return names.at(num - 1);
    }
    return QString();
}

QString layoutLabel(const QVariantList& layouts, const QString& id)
{
    for (const QVariant& lv : layouts) {
        const QVariantMap m = lv.toMap();
        if (m.value(QStringLiteral("id")).toString() == id) {
            // Layouts are serialized via `toVariantMap(LayoutPreview)`, which
            // stamps the friendly label under `displayName`, not `name`.
            const QString name = m.value(QStringLiteral("displayName")).toString();
            return name.isEmpty() ? id : name;
        }
    }
    return id;
}

QString tilingAlgorithmLabel(const QVariantList& layouts, const QString& algorithmToken)
{
    // Try the prefixed form first, then fall back to the bare token (the
    // bare-keyed shape PhosphorTiles can also ship, and already-prefixed
    // data).
    const QString prefixed = PhosphorLayout::LayoutId::makeAutotileId(algorithmToken);
    const QString label = layoutLabel(layouts, prefixed);
    return label == prefixed ? layoutLabel(layouts, algorithmToken) : label;
}

QString zoneLabel(const QVariantList& zoneOptions, const QString& zoneId)
{
    if (zoneId.isEmpty()) {
        return zoneId;
    }
    for (const QVariant& ov : zoneOptions) {
        const QVariantMap option = ov.toMap();
        if (option.value(QStringLiteral("id")).toString().compare(zoneId, Qt::CaseInsensitive) == 0) {
            return option.value(QStringLiteral("displayName")).toString();
        }
    }
    return zoneId;
}

QStringList zoneNames(const QList<PhosphorZones::Layout*>& layouts)
{
    QStringList names;
    QSet<QString> seen;
    for (PhosphorZones::Layout* layout : layouts) {
        if (!layout) {
            continue;
        }
        for (PhosphorZones::Zone* zone : layout->zones()) {
            if (!zone) {
                continue;
            }
            const QString name = zone->name().trimmed();
            // Never offer a name the rule validator would refuse (the editor
            // caps zone names far below this; only a hand-edited layout can
            // carry one this long).
            if (name.isEmpty() || name.size() > PhosphorEngineRules::MaxZoneNameLength) {
                continue;
            }
            const QString key = name.toCaseFolded();
            if (seen.contains(key)) {
                continue;
            }
            seen.insert(key);
            names.append(name);
        }
    }
    std::sort(names.begin(), names.end(), [](const QString& a, const QString& b) {
        return QString::localeAwareCompare(a, b) < 0;
    });
    return names;
}

QString animationEventLabel(const QVariantList& eventSections, const QString& path)
{
    if (path.isEmpty()) {
        return QString();
    }
    for (const QVariant& sectionVar : eventSections) {
        const QVariantMap section = sectionVar.toMap();
        const QVariantList paths = section.value(QStringLiteral("paths")).toList();
        for (const QVariant& pathVar : paths) {
            const QVariantMap entry = pathVar.toMap();
            if (entry.value(QStringLiteral("path")).toString() != path
                || entry.value(QStringLiteral("isCategory")).toBool()) {
                continue;
            }
            const QString sectionLabel = section.value(QStringLiteral("label")).toString();
            const QString eventLabel = entry.value(QStringLiteral("label")).toString();
            if (sectionLabel.isEmpty()) {
                return eventLabel.isEmpty() ? path : eventLabel;
            }
            return PlacementI18n::tr("%1 · %2", "animation section, then the event inside it")
                .arg(sectionLabel, eventLabel.isEmpty() ? path : eventLabel);
        }
    }
    return QString();
}

PhosphorZones::AssignmentEntry defaultAssignment(const Settings& settings,
                                                 const std::function<bool(const QUuid&)>& layoutExists)
{
    PhosphorZones::AssignmentEntry entry;
    if (settings.suppressDefaultLayoutAssignment()) {
        return entry;
    }
    if (settings.snappingEnabled()) {
        entry.mode = PhosphorZones::AssignmentEntry::Snapping;
        QString layoutId = settings.defaultLayoutId();
        if (!layoutId.isEmpty() && layoutId != PhosphorZones::NoSnappingLayout) {
            const QUuid uuid = QUuid::fromString(layoutId);
            if (uuid.isNull() || !layoutExists || !layoutExists(uuid)) {
                layoutId.clear();
            }
        }
        entry.snappingLayout = layoutId;
        return entry;
    }
    const QString algorithm = settings.autotileEnabled() ? settings.defaultAutotileAlgorithm() : QString();
    if (!algorithm.isEmpty()) {
        entry.mode = PhosphorZones::AssignmentEntry::Autotile;
        entry.tilingAlgorithm = algorithm;
    }
    return entry;
}

} // namespace PhosphorPlacementSettings::RuleLookups
