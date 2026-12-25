// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "rulepickeroptions.h"

#include "placementi18n.h"
#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/Zone.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QStringList>
#include <QVariantMap>

#include <algorithm>
#include <utility>

namespace PhosphorPlacementSettings::RulePickerOptions {

namespace {

class LabelSet
{
public:
    explicit LabelSet(const QStringList& typedNames)
    {
        for (const QString& name : typedNames) {
            if (!name.isEmpty()) {
                m_reserved.insert(keyOf(name));
            }
        }
    }

    QString take(const QString& typedName, const QString& fallback)
    {
        const bool typed = !typedName.isEmpty();
        const QString base = typed ? typedName : fallback;
        bool free = typed ? !m_used.contains(keyOf(base)) : !isTaken(base);
        QString label = base;
        for (int n = 2; !free; ++n) {
            label = PlacementI18n::tr("%1 (%2)", "a name, then a number telling it apart from others of the same name")
                        .arg(base, QString::number(n));
            free = !isTaken(label);
        }
        m_used.insert(keyOf(label));
        return label;
    }

private:
    static QString keyOf(QString label)
    {
        return label.toLower().replace(QLatin1Char('/'), QChar(0x2215));
    }

    bool isTaken(const QString& label) const
    {
        const QString key = keyOf(label);
        return m_used.contains(key) || m_reserved.contains(key);
    }

    QSet<QString> m_reserved;
    QSet<QString> m_used;
};

} // namespace

QVariantList zoneMatchOptions(const QVector<PhosphorZones::Layout*>& layouts)
{
    QVector<const PhosphorZones::Layout*> ordered;
    ordered.reserve(layouts.size());
    for (const PhosphorZones::Layout* layout : layouts) {
        if (layout) {
            ordered.append(layout);
        }
    }
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const PhosphorZones::Layout* a, const PhosphorZones::Layout* b) {
                         return a->name().trimmed().toLower() < b->name().trimmed().toLower();
                     });

    QStringList typedLayoutNames;
    for (const PhosphorZones::Layout* layout : std::as_const(ordered)) {
        typedLayoutNames.append(layout->name().trimmed());
    }
    LabelSet layoutLabels(typedLayoutNames);

    QVariantList options;
    for (int layoutOrder = 0; layoutOrder < ordered.size(); ++layoutOrder) {
        const PhosphorZones::Layout* layout = ordered.at(layoutOrder);
        const QString layoutName =
            layoutLabels.take(typedLayoutNames.at(layoutOrder), PlacementI18n::tr("Unnamed layout"));

        QVector<const PhosphorZones::Zone*> zones;
        QStringList typedZoneNames;
        for (const PhosphorZones::Zone* zone : layout->zones()) {
            if (zone) {
                zones.append(zone);
                typedZoneNames.append(zone->name().trimmed());
            }
        }
        std::stable_sort(zones.begin(), zones.end(), [](const PhosphorZones::Zone* a, const PhosphorZones::Zone* b) {
            return a->zoneNumber() < b->zoneNumber();
        });
        LabelSet zoneLabels(typedZoneNames);
        for (const PhosphorZones::Zone* zone : std::as_const(zones)) {
            const QString zoneName =
                zoneLabels.take(zone->name().trimmed(), PlacementI18n::tr("Zone %1").arg(zone->zoneNumber()));
            QVariantMap option;
            option[QStringLiteral("id")] = zone->id().toString();
            option[QStringLiteral("displayName")] = PlacementI18n::tr("%1 — %2").arg(layoutName, zoneName);
            option[QStringLiteral("zoneName")] = zoneName;
            option[QStringLiteral("layoutName")] = layoutName;
            option[QStringLiteral("layoutOrder")] = layoutOrder;
            options.append(option);
        }
    }
    return options;
}

QVariantList runningWindows(const QJsonValue& payload)
{
    if (!payload.isArray()) {
        qCWarning(lcCore) << "RulePickerOptions::runningWindows: payload JSON is not an array";
        return {};
    }

    const QJsonArray array = payload.toArray();
    QVariantList result;
    result.reserve(array.size());
    for (const QJsonValue& value : array) {
        if (!value.isObject()) {
            continue;
        }
        const QJsonObject obj = value.toObject();
        const QString desktopFile = obj.value(QLatin1StringView("appId")).toString();
        const QString rawWindowClass = obj.value(QLatin1StringView("windowClass")).toString();
        const QString caption = obj.value(QLatin1StringView("title")).toString();
        const QString normalizedClass = PhosphorIdentity::WindowId::normalizeAppId(desktopFile, rawWindowClass);
        const QString appName = PhosphorIdentity::WindowId::deriveShortName(normalizedClass);

        QVariantMap item;
        item[QStringLiteral("windowClass")] = normalizedClass;
        item[QStringLiteral("rawWindowClass")] = rawWindowClass;
        item[QStringLiteral("appName")] = appName;
        item[QStringLiteral("caption")] = caption;
        item[QStringLiteral("desktopFile")] = desktopFile;
        result.append(std::move(item));
    }
    return result;
}

} // namespace PhosphorPlacementSettings::RulePickerOptions
