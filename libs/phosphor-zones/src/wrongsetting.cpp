// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorZones/WrongSetting.h>

#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include "layoutsettingskeys.h"

#include <QColor>
#include <QJsonArray>
#include <QUuid>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace PhosphorZones {

namespace {

using Expected = WrongSetting::Expected;

struct KnownSetting
{
    QLatin1String key;
    Expected expected;
    /// For a list, what each entry must be
    Expected entry = Expected::ValidValue;
};

// The types that Layout::fromJson(), Zone::fromJson() and deserializeAllowLists() read.
constexpr std::array layoutSettings{
    KnownSetting{ZoneJsonKeys::ZonePadding, Expected::WholeNumber},
    KnownSetting{ZoneJsonKeys::OuterGap, Expected::WholeNumber},
    KnownSetting{ZoneJsonKeys::UsePerSideOuterGap, Expected::Bool},
    KnownSetting{ZoneJsonKeys::OuterGapTop, Expected::WholeNumber},
    KnownSetting{ZoneJsonKeys::OuterGapBottom, Expected::WholeNumber},
    KnownSetting{ZoneJsonKeys::OuterGapLeft, Expected::WholeNumber},
    KnownSetting{ZoneJsonKeys::OuterGapRight, Expected::WholeNumber},
    KnownSetting{ZoneJsonKeys::ShowZoneNumbers, Expected::Bool},
    KnownSetting{ZoneJsonKeys::OverlayDisplayMode, Expected::WholeNumber},
    KnownSetting{ZoneJsonKeys::AutoAssign, Expected::Bool},
    KnownSetting{ZoneJsonKeys::HiddenFromSelector, Expected::Bool},
    KnownSetting{ZoneJsonKeys::UseFullScreenGeometry, Expected::Bool},
    KnownSetting{ZoneJsonKeys::AllowedScreens, Expected::List, Expected::Text},
    KnownSetting{ZoneJsonKeys::AllowedDesktops, Expected::List, Expected::WholeNumber},
    KnownSetting{ZoneJsonKeys::AllowedActivities, Expected::List, Expected::Text},
};

constexpr std::array zoneNumbersAndFlags{
    KnownSetting{ZoneJsonKeys::ActiveOpacity, Expected::Number},
    KnownSetting{ZoneJsonKeys::InactiveOpacity, Expected::Number},
    KnownSetting{ZoneJsonKeys::BorderWidth, Expected::WholeNumber},
    KnownSetting{ZoneJsonKeys::BorderRadius, Expected::WholeNumber},
    KnownSetting{ZoneJsonKeys::UseCustomColors, Expected::Bool},
    KnownSetting{ZoneJsonKeys::OverlayDisplayMode, Expected::WholeNumber},
};

constexpr std::array zoneColors{ZoneJsonKeys::HighlightColor, ZoneJsonKeys::InactiveColor, ZoneJsonKeys::BorderColor};

bool isGood(const QJsonValue& value, Expected expected)
{
    switch (expected) {
    case Expected::Object:
        return value.isObject();
    case Expected::List:
        return value.isArray();
    case Expected::Bool:
        return value.isBool();
    case Expected::WholeNumber: {
        const double number = value.toDouble();
        return value.isDouble() && number == std::floor(number) && number >= std::numeric_limits<int>::min()
            && number <= std::numeric_limits<int>::max();
    }
    case Expected::Number:
        return value.isDouble();
    case Expected::Text:
        return value.isString();
    case Expected::ValidValue:
        break;
    }
    return true;
}

/// The schema check of a layout refuses the whole layout for a number that no 64-bit integer can hold.
bool hasTooLargeNumber(const QJsonValue& value)
{
    if (value.isArray()) {
        return std::ranges::any_of(value.toArray(), hasTooLargeNumber);
    }
    if (value.isObject()) {
        const QJsonObject object = value.toObject();
        return std::any_of(object.constBegin(), object.constEnd(), hasTooLargeNumber);
    }
    return value.isDouble() && std::abs(value.toDouble()) >= 0x1p63;
}

template<std::size_t N>
void check(const QJsonObject& object, const QStringList& path, const std::array<KnownSetting, N>& known,
           QList<WrongSetting>& wrong)
{
    for (const KnownSetting& setting : known) {
        const auto it = object.constFind(setting.key);
        if (it == object.constEnd()) {
            continue;
        }
        const QStringList place = QStringList(path) << QString(setting.key);
        if (!isGood(it.value(), setting.expected)) {
            wrong.append({.path = place, .expected = setting.expected});
        } else if (!std::ranges::all_of(it->toArray(), [&setting](const QJsonValue& entry) {
                       return isGood(entry, setting.entry);
                   })) {
            wrong.append({.path = place, .expected = Expected::ValidValue});
        }
    }
}

void checkZone(const QJsonObject& appearance, const QStringList& path, QList<WrongSetting>& wrong)
{
    for (const QLatin1String key : zoneColors) {
        const auto it = appearance.constFind(key);
        if (it == appearance.constEnd()) {
            continue;
        }
        if (!it->isString()) {
            wrong.append({.path = QStringList(path) << QString(key), .expected = Expected::Text});
        } else if (!QColor(it->toString()).isValid()) {
            wrong.append({.path = QStringList(path) << QString(key), .expected = Expected::ValidValue});
        }
    }
    check(appearance, path, zoneNumbersAndFlags, wrong);
    // The layout gets all of the object, so an unknown name counts here.
    for (auto it = appearance.constBegin(); it != appearance.constEnd(); ++it) {
        const QStringList place = QStringList(path) << it.key();
        if (hasTooLargeNumber(it.value()) && !std::ranges::contains(wrong, place, &WrongSetting::path)) {
            wrong.append({.path = place, .expected = Expected::ValidValue});
        }
    }
}

bool isLayoutId(const QString& key)
{
    return PhosphorLayout::LayoutId::hasModePrefix(key) || !QUuid::fromString(key).isNull();
}

QJsonValue valueAt(const QJsonObject& root, const QStringList& path)
{
    QJsonValue value = root;
    for (const QString& name : path) {
        value = value.toObject().value(name);
    }
    return value;
}

QJsonObject withValue(QJsonObject object, const QStringList& path, const QJsonValue& value)
{
    const QString& name = path.constFirst();
    if (value.isUndefined() && !object.contains(name)) {
        return object;
    }
    const QJsonValue changed =
        path.size() == 1 ? value : QJsonValue(withValue(object.value(name).toObject(), path.sliced(1), value));
    if (changed.isUndefined()) {
        object.remove(name);
    } else {
        object.insert(name, changed);
    }
    return object;
}

} // namespace

QList<WrongSetting> WrongSetting::inLayoutSettings(const QJsonObject& root)
{
    QList<WrongSetting> wrong;
    for (auto layout = root.constBegin(); layout != root.constEnd(); ++layout) {
        const QStringList path{layout.key()};
        if (!layout->isObject()) {
            // Another name at the root is not one of a layout, for example the version.
            if (isLayoutId(layout.key())) {
                wrong.append({.path = path, .expected = Expected::Object});
            }
            continue;
        }
        const QJsonObject settings = layout->toObject();
        check(settings, path, layoutSettings, wrong);
        const auto zones = settings.constFind(LayoutSettingsKeys::ZoneAppearanceMap);
        if (zones == settings.constEnd()) {
            continue;
        }
        const QStringList zonesPath = QStringList(path) << QString(LayoutSettingsKeys::ZoneAppearanceMap);
        if (!zones->isObject()) {
            wrong.append({.path = zonesPath, .expected = Expected::Object});
            continue;
        }
        const QJsonObject zoneMap = zones->toObject();
        for (auto zone = zoneMap.constBegin(); zone != zoneMap.constEnd(); ++zone) {
            const QStringList zonePath = QStringList(zonesPath) << zone.key();
            if (zone->isObject()) {
                checkZone(zone->toObject(), zonePath, wrong);
            } else {
                wrong.append({.path = zonePath, .expected = Expected::Object});
            }
        }
    }
    return wrong;
}

QList<WrongSetting> WrongSetting::inQuickLayouts(const QJsonObject& root)
{
    QList<WrongSetting> wrong;
    const auto checkModeSlots = [&wrong](const QString& mode, const QJsonObject& quickSlots) {
        for (int number = 1; number <= LayoutRegistry::QuickSlotCount; ++number) {
            const QString slot = QString::number(number);
            const auto layout = quickSlots.constFind(slot);
            if (layout == quickSlots.constEnd()) {
                continue;
            }
            const QString id = layout->toString();
            if (!layout->isString()) {
                wrong.append({.path = {mode, slot}, .expected = Expected::Text});
            } else if ((PhosphorLayout::LayoutId::isAutotile(id)
                        && PhosphorLayout::LayoutId::extractAlgorithmId(id) == NoTilingAlgorithm)
                       || (PhosphorLayout::LayoutId::hasModePrefix(id, mode)
                           && PhosphorLayout::LayoutId::payloadOfView(id) == NoTilingAlgorithm)) {
                // "No tiling" is the choice of a screen, and no layout.
                wrong.append({.path = {mode, slot}, .expected = Expected::ValidValue});
            }
        }
    };

    for (const QLatin1String mode : {LayoutRegistry::QuickSlotsSnappingKey, LayoutRegistry::QuickSlotsAutotileKey,
                                     LayoutRegistry::QuickSlotsScrollingKey}) {
        const auto found = root.constFind(mode);
        if (found == root.constEnd()) {
            continue;
        }
        if (!found->isObject()) {
            wrong.append({.path = {QString(mode)}, .expected = Expected::Object});
            continue;
        }
        checkModeSlots(QString(mode), found->toObject());
    }

    for (auto it = root.constBegin(); it != root.constEnd(); ++it) {
        const QString& mode = it.key();
        if (mode == LayoutRegistry::QuickSlotsSnappingKey || mode == LayoutRegistry::QuickSlotsAutotileKey
            || mode == LayoutRegistry::QuickSlotsScrollingKey) {
            continue;
        }
        if (!PhosphorLayout::ModeId::isValid(mode)) {
            continue;
        }
        if (!it.value().isObject()) {
            wrong.append({.path = {mode}, .expected = Expected::Object});
            continue;
        }
        checkModeSlots(mode, it.value().toObject());
    }
    return wrong;
}

QJsonObject WrongSetting::withoutUnchanged(QJsonObject settings, const QList<WrongSetting>& wrong,
                                           const QString& layoutId, const QJsonObject& unchanged,
                                           const QJsonObject& stored)
{
    for (const WrongSetting& setting : wrong) {
        if (setting.path.constFirst() != layoutId) {
            continue;
        }
        const QStringList path = setting.path.sliced(1);
        if (path.isEmpty()) {
            return settings == unchanged ? stored : settings;
        }
        if (path.constFirst() == LayoutSettingsKeys::ZoneAppearanceMap && path.size() > 1
            && valueAt(settings, path.first(2)).isUndefined()) {
            // The layout has no such zone any more.
            continue;
        }
        if (path.constFirst() == ZoneJsonKeys::UsePerSideOuterGap
            && settings.value(path.constFirst()) == unchanged.value(path.constFirst())) {
            // A layout without this flag does not write its side gaps.
            for (const QLatin1String gap : {ZoneJsonKeys::OuterGapTop, ZoneJsonKeys::OuterGapBottom,
                                            ZoneJsonKeys::OuterGapLeft, ZoneJsonKeys::OuterGapRight}) {
                if (!settings.contains(gap) && !unchanged.contains(gap) && stored.contains(gap)) {
                    settings.insert(gap, stored.value(gap));
                }
            }
        }
        if (valueAt(settings, path) == valueAt(unchanged, path) && valueAt(settings, path) != valueAt(stored, path)) {
            settings = withValue(std::move(settings), path, valueAt(stored, path));
        }
    }
    return settings;
}

QJsonObject WrongSetting::corrected(QJsonObject root, const QList<WrongSetting>& wrong, const QJsonObject& before)
{
    for (const WrongSetting& setting : wrong) {
        root = withValue(std::move(root), setting.path, valueAt(before, setting.path));
    }
    return root;
}

} // namespace PhosphorZones
