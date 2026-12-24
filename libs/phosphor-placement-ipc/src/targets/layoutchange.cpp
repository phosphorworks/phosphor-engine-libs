// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "layoutchange.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorLayoutApi/AspectRatioClass.h>
#include <PhosphorZones/ScrollingTemplate.h>
#include <PhosphorZones/ZoneDefaults.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <QColor>
#include <QJsonArray>
#include <QJsonValue>
#include <QLatin1StringView>
#include <QList>
#include <QSet>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <utility>

namespace PhosphorPlacementIpc {

namespace {

namespace Key = ::PhosphorZones::ZoneJsonKeys;
using PhosphorEngineRuntime::ConfigDefaults;
using PhosphorLayout::AspectRatioClass;

using Checked = std::expected<void, LayoutFault>;
/// Checks a value with the given place.
using Check = std::function<Checked(const QJsonValue& value, const QString& path)>;

struct Member
{
    QLatin1StringView name;
    Check check;
    bool isRequired = false;
};

/// Far more pixels than all the screens have.
constexpr double kMaxPixels = 1'000'000;
constexpr double kMaxAspectRatio = 1'000;
/// The rounding of a client that computes shares.
constexpr double kShareTolerance = 0.001;
constexpr qsizetype kMaxZones = 1024;
constexpr qsizetype kMaxAllowed = 256;
constexpr int kMaxIdLength = 512;

std::unexpected<LayoutFault> layoutFault(const QString& path, const QString& message)
{
    return std::unexpected(LayoutFault{.message = message, .path = path});
}

QString memberPath(const QString& path, const QString& name)
{
    return path.isEmpty() ? name : path + QLatin1Char('.') + name;
}

bool isNumber(const QJsonValue& value, double number)
{
    return value.isDouble() && value.toDouble() == number;
}

Check boolean()
{
    return [](const QJsonValue& value, const QString& path) -> Checked {
        return value.isBool() ? Checked() : layoutFault(path, QStringLiteral("this is not a bool"));
    };
}

Check text(int minimum, int maximum)
{
    return [=](const QJsonValue& value, const QString& path) -> Checked {
        const qsizetype length = value.toString().size();
        if (!value.isString() || length < minimum || length > maximum) {
            return layoutFault(path,
                               QStringLiteral("this is not a text with %1 to %2 characters").arg(minimum).arg(maximum));
        }
        return {};
    };
}

/// The engine cuts the end of such a text: a space, or the first half of a character.
Check trimmedText(int minimum, int maximum)
{
    return [=, check = text(minimum, maximum)](const QJsonValue& value, const QString& path) -> Checked {
        Checked checked = check(value, path);
        if (checked && PhosphorEngineRuntime::clampName(value.toString(), maximum) != value.toString()) {
            return layoutFault(path, QStringLiteral("this text ends with a space or with half of a character"));
        }
        return checked;
    };
}

Check number(double minimum, double maximum)
{
    return [=](const QJsonValue& value, const QString& path) -> Checked {
        if (!value.isDouble() || value.toDouble() < minimum || value.toDouble() > maximum) {
            return layoutFault(path, QStringLiteral("this is not a number from %1 to %2").arg(minimum).arg(maximum));
        }
        return {};
    };
}

Check wholeNumber(int minimum, int maximum)
{
    return [=](const QJsonValue& value, const QString& path) -> Checked {
        const double given = value.toDouble();
        if (!value.isDouble() || given != std::floor(given) || given < minimum || given > maximum) {
            return layoutFault(path,
                               QStringLiteral("this is not a whole number from %1 to %2").arg(minimum).arg(maximum));
        }
        return {};
    };
}

/// -1 is the global setting.
Check setting(int minimum, int maximum)
{
    return [check = wholeNumber(minimum, maximum)](const QJsonValue& value, const QString& path) -> Checked {
        return isNumber(value, -1) ? Checked() : check(value, path);
    };
}

Check extent()
{
    return [check = number(0, 1)](const QJsonValue& value, const QString& path) -> Checked {
        return isNumber(value, 0) ? layoutFault(path, QStringLiteral("this is 0")) : check(value, path);
    };
}

Check uuid()
{
    return [](const QJsonValue& value, const QString& path) -> Checked {
        return QUuid::fromString(value.toString()).isNull() ? layoutFault(path, QStringLiteral("this is not a UUID"))
                                                            : Checked();
    };
}

Check color()
{
    return [](const QJsonValue& value, const QString& path) -> Checked {
        return QColor::isValidColorName(value.toString()) ? Checked()
                                                          : layoutFault(path, QStringLiteral("this is not a color"));
    };
}

std::optional<AspectRatioClass> aspectRatioClass(const QJsonValue& value)
{
    for (const AspectRatioClass known : {AspectRatioClass::Any, AspectRatioClass::Standard, AspectRatioClass::Ultrawide,
                                         AspectRatioClass::SuperUltrawide, AspectRatioClass::Portrait}) {
        if (value == QJsonValue(PhosphorLayout::ScreenClassification::toString(known))
            || isNumber(value, static_cast<int>(known))) {
            return known;
        }
    }
    return std::nullopt;
}

Check aspectRatio()
{
    return [](const QJsonValue& value, const QString& path) -> Checked {
        return aspectRatioClass(value) ? Checked() : layoutFault(path, QStringLiteral("no such class of screens"));
    };
}

Check list(const Check& check, qsizetype minimum, qsizetype maximum)
{
    return [=](const QJsonValue& value, const QString& path) -> Checked {
        const QJsonArray items = value.toArray();
        if (!value.isArray() || items.size() < minimum || items.size() > maximum) {
            return layoutFault(path,
                               QStringLiteral("this is not a list with %1 to %2 entries").arg(minimum).arg(maximum));
        }
        for (qsizetype i = 0; i < items.size(); ++i) {
            if (Checked checked = check(items.at(i), QStringLiteral("%1[%2]").arg(path).arg(i)); !checked) {
                return checked;
            }
        }
        return {};
    };
}

/// The widths or heights to cycle through. The engine sorts them and drops an entry that
/// is too near to another one, and `presetIndex` would then be a different one.
Check presets()
{
    using namespace PhosphorZones;
    return [check = list(number(MinTemplateFraction, 1), 0, MaxTemplateColumns)](const QJsonValue& value,
                                                                                 const QString& path) -> Checked {
        if (Checked checked = check(value, path); !checked) {
            return checked;
        }
        const QJsonArray items = value.toArray();
        for (qsizetype i = 1; i < items.size(); ++i) {
            // As normalizePresetList() compares them
            if (items.at(i).toDouble() < items.at(i - 1).toDouble()
                || std::abs(items.at(i - 1).toDouble() - items.at(i).toDouble()) < FractionDedupeEpsilon) {
                return layoutFault(QStringLiteral("%1[%2]").arg(path).arg(i),
                                   QStringLiteral("this is not larger than the entry before by at least %1")
                                       .arg(FractionDedupeEpsilon));
            }
        }
        return {};
    };
}

/// A member that is not in @p members is a wrong spelling, or the client would lose it.
Check object(const QList<Member>& members)
{
    return [members](const QJsonValue& value, const QString& path) -> Checked {
        if (!value.isObject()) {
            return layoutFault(path, QStringLiteral("this is not an object"));
        }
        const QJsonObject given = value.toObject();
        for (auto it = given.begin(); it != given.end(); ++it) {
            if (std::none_of(members.cbegin(), members.cend(), [&it](const Member& member) {
                    return member.name == it.key();
                })) {
                return layoutFault(memberPath(path, it.key()), QStringLiteral("no member '%1' here").arg(it.key()));
            }
        }
        for (const Member& member : members) {
            const QString place = memberPath(path, member.name);
            const auto it = given.constFind(member.name);
            if (it == given.constEnd()) {
                if (member.isRequired) {
                    return layoutFault(place, QStringLiteral("the member '%1' is missing").arg(member.name));
                }
                continue;
            }
            if (Checked checked = member.check(*it, place); !checked) {
                return checked;
            }
        }
        return {};
    };
}

/// What an algorithm has too
QList<Member> settingMembers()
{
    const Check innerGap = setting(ConfigDefaults::innerGapMin(), ConfigDefaults::innerGapMax());
    return {
        {.name = Key::ZonePadding, .check = innerGap},
        {.name = Key::OuterGap, .check = setting(ConfigDefaults::outerGapMin(), ConfigDefaults::outerGapMax())},
        {.name = Key::UsePerSideOuterGap, .check = boolean()},
        {.name = Key::OuterGapTop,
         .check = setting(ConfigDefaults::outerGapTopMin(), ConfigDefaults::outerGapTopMax())},
        {.name = Key::OuterGapBottom,
         .check = setting(ConfigDefaults::outerGapBottomMin(), ConfigDefaults::outerGapBottomMax())},
        {.name = Key::OuterGapLeft,
         .check = setting(ConfigDefaults::outerGapLeftMin(), ConfigDefaults::outerGapLeftMax())},
        {.name = Key::OuterGapRight,
         .check = setting(ConfigDefaults::outerGapRightMin(), ConfigDefaults::outerGapRightMax())},
        {.name = Key::OverlayDisplayMode,
         .check = setting(ConfigDefaults::overlayDisplayModeMin(), ConfigDefaults::overlayDisplayModeMax())},
        {.name = Key::AllowedScreens, .check = list(text(1, kMaxIdLength), 0, kMaxAllowed)},
        {.name = Key::AllowedDesktops, .check = list(wholeNumber(1, std::numeric_limits<int>::max()), 0, kMaxAllowed)},
        {.name = Key::AllowedActivities, .check = list(text(1, kMaxIdLength), 0, kMaxAllowed)},
    };
}

Check zoneCheck()
{
    const Check share = number(0, 1);
    const Check pixels = number(-kMaxPixels, kMaxPixels);
    const Check length = number(0, kMaxPixels);
    const Check size = wholeNumber(0, std::numeric_limits<int>::max());
    const Check members = object({
        {.name = Key::Id, .check = uuid()},
        {.name = Key::Name, .check = trimmedText(0, PhosphorEngineRuntime::MaxLayoutNameLength)},
        {.name = Key::ZoneNumber, .check = size},
        {.name = Key::RelativeGeometry,
         .check = object({{.name = Key::X, .check = share, .isRequired = true},
                          {.name = Key::Y, .check = share, .isRequired = true},
                          {.name = Key::Width, .check = extent(), .isRequired = true},
                          {.name = Key::Height, .check = extent(), .isRequired = true}}),
         .isRequired = true},
        {.name = Key::GeometryMode, .check = wholeNumber(0, 1)},
        {.name = Key::FixedGeometry,
         .check = object({{.name = Key::X, .check = pixels, .isRequired = true},
                          {.name = Key::Y, .check = pixels, .isRequired = true},
                          {.name = Key::Width, .check = length, .isRequired = true},
                          {.name = Key::Height, .check = length, .isRequired = true}})},
        {.name = Key::Appearance,
         .check = object(
             {{.name = Key::HighlightColor, .check = color()},
              {.name = Key::InactiveColor, .check = color()},
              {.name = Key::BorderColor, .check = color()},
              {.name = Key::ActiveOpacity, .check = share},
              {.name = Key::InactiveOpacity, .check = share},
              {.name = Key::BorderWidth, .check = wholeNumber(0, PhosphorZones::ZoneDefaults::BorderWidthMax)},
              {.name = Key::BorderRadius, .check = wholeNumber(0, PhosphorZones::ZoneDefaults::BorderRadiusMax)},
              {.name = Key::UseCustomColors, .check = boolean()},
              {.name = Key::OverlayDisplayMode,
               .check = setting(ConfigDefaults::overlayDisplayModeMin(), ConfigDefaults::overlayDisplayModeMax())}})},
    });
    return [members](const QJsonValue& value, const QString& path) -> Checked {
        if (Checked checked = members(value, path); !checked) {
            return checked;
        }
        const QJsonObject zone = value.toObject();
        const QJsonObject fixed = zone.value(Key::FixedGeometry).toObject();
        if (zone.value(Key::GeometryMode).toInt() == 1) {
            // The shares of a fixed zone are only for a preview.
            return fixed.value(Key::Width).toDouble() > 0 && fixed.value(Key::Height).toDouble() > 0
                ? Checked()
                : layoutFault(memberPath(path, Key::FixedGeometry), QStringLiteral("a fixed zone has a size"));
        }
        if (zone.contains(Key::FixedGeometry)) {
            return layoutFault(memberPath(path, Key::FixedGeometry), QStringLiteral("this needs `geometryMode` 1"));
        }
        const QJsonObject shares = zone.value(Key::RelativeGeometry).toObject();
        for (const auto& [start, extent] : {std::pair(Key::X, Key::Width), std::pair(Key::Y, Key::Height)}) {
            if (shares.value(start).toDouble() + shares.value(extent).toDouble() > 1 + kShareTolerance) {
                return layoutFault(memberPath(memberPath(path, Key::RelativeGeometry), extent),
                                   QStringLiteral("the zone ends outside the screen"));
            }
        }
        return {};
    };
}

QList<Member> zoneLayoutMembers()
{
    constexpr int least = std::numeric_limits<int>::min();
    constexpr int most = std::numeric_limits<int>::max();
    return QList<Member>{
               {.name = Key::Id, .check = text(1, kMaxIdLength)},
               {.name = Key::Name,
                .check = trimmedText(1, PhosphorEngineRuntime::MaxLayoutNameLength),
                .isRequired = true},
               {.name = Key::Description, .check = text(0, most)},
               {.name = Key::ShowZoneNumbers, .check = boolean()},
               {.name = Key::DefaultOrder, .check = wholeNumber(least, most)},
               {.name = Key::HiddenFromSelector, .check = boolean()},
               {.name = Key::AutoAssign, .check = boolean()},
               {.name = Key::UseFullScreenGeometry, .check = boolean()},
               {.name = Key::FixedGeometryInDevicePixels, .check = boolean()},
               {.name = Key::AspectRatioClassKey, .check = aspectRatio()},
               {.name = Key::MinAspectRatio, .check = number(0, kMaxAspectRatio)},
               {.name = Key::MaxAspectRatio, .check = number(0, kMaxAspectRatio)},
               {.name = Key::Zones, .check = list(zoneCheck(), 1, kMaxZones), .isRequired = true},
           }
    + settingMembers();
}

} // namespace

std::expected<void, LayoutFault> checkZoneLayout(const QJsonObject& layout)
{
    static const Check check = object(zoneLayoutMembers());
    if (Checked checked = check(layout, {}); !checked) {
        return checked;
    }
    // The file has no gap for a side without the switch.
    if (!layout.value(Key::UsePerSideOuterGap).toBool()) {
        for (const auto& side : {Key::OuterGapTop, Key::OuterGapBottom, Key::OuterGapLeft, Key::OuterGapRight}) {
            if (!isNumber(layout.value(side).toDouble(-1), -1)) {
                return layoutFault(side, QStringLiteral("this needs '%1'").arg(Key::UsePerSideOuterGap));
            }
        }
    }
    const double least = layout.value(Key::MinAspectRatio).toDouble();
    const double most = layout.value(Key::MaxAspectRatio).toDouble();
    if (most > 0 && least > most) {
        return layoutFault(Key::MaxAspectRatio, QStringLiteral("this is less than '%1'").arg(Key::MinAspectRatio));
    }
    QSet<QUuid> ids;
    QSet<int> numbers;
    const QJsonArray zones = layout.value(Key::Zones).toArray();
    for (qsizetype i = 0; i < zones.size(); ++i) {
        // A zone without a number gets the one of its place.
        const int given = zones.at(i).toObject().value(Key::ZoneNumber).toInt();
        const int number = given > 0 ? given : static_cast<int>(i) + 1;
        if (numbers.contains(number)) {
            return layoutFault(QStringLiteral("%1[%2].%3").arg(Key::Zones).arg(i).arg(Key::ZoneNumber),
                               QStringLiteral("another zone of the layout has the number %1").arg(number));
        }
        numbers.insert(number);
        const QUuid id = QUuid::fromString(zones.at(i).toObject().value(Key::Id).toString());
        if (id.isNull()) {
            continue;
        }
        if (ids.contains(id)) {
            return layoutFault(QStringLiteral("%1[%2].%3").arg(Key::Zones).arg(i).arg(Key::Id),
                               QStringLiteral("another zone of the layout has this ID"));
        }
        ids.insert(id);
    }
    return {};
}

std::expected<void, LayoutFault> checkTemplate(const QJsonObject& layout)
{
    using namespace PhosphorZones;
    constexpr QLatin1StringView kWidth("defaultColumnWidth");
    constexpr QLatin1StringView kWidthKind("kind");
    constexpr QLatin1StringView kWidthValue("value");
    constexpr QLatin1StringView kPresetIndex("presetIndex");
    constexpr QLatin1StringView kPresets("presetColumnWidths");
    const Check share = number(MinTemplateFraction, 1);
    const Check display = wholeNumber(0, 1);
    static const Check check = object({
        {.name = Key::Id, .check = text(1, kMaxIdLength)},
        {.name = Key::Name, .check = trimmedText(1, PhosphorEngineRuntime::MaxLayoutNameLength), .isRequired = true},
        {.name = Key::Description, .check = trimmedText(0, PhosphorEngineRuntime::MaxTemplateDescriptionLength)},
        {.name = QLatin1StringView("columns"),
         .check = list(object({{.name = Key::Width, .check = share, .isRequired = true},
                               {.name = QLatin1StringView("display"), .check = display}}),
                       0, MaxTemplateColumns)},
        {.name = kWidth,
         .check = object({{.name = kWidthKind,
                           .check = wholeNumber(DefaultWidthKindProportion, DefaultWidthKindPreset),
                           .isRequired = true},
                          {.name = kWidthValue, .check = number(0, kMaxPixels)},
                          {.name = kPresetIndex, .check = wholeNumber(0, MaxTemplateColumns)}})},
        {.name = QLatin1StringView("defaultColumnDisplay"), .check = display},
        {.name = kPresets, .check = presets()},
        {.name = QLatin1StringView("presetWindowHeights"), .check = presets()},
    });
    if (Checked checked = check(layout, {}); !checked) {
        return checked;
    }
    // ScrollingTemplate::normalize() would change these.
    const QJsonObject width = layout.value(kWidth).toObject();
    const int kind = width.value(kWidthKind).toInt(-1);
    const double value = width.value(kWidthValue).toDouble(0.5);
    if (kind == DefaultWidthKindProportion && (value < MinTemplateFraction || value > 1)) {
        return layoutFault(memberPath(kWidth, kWidthValue),
                           QStringLiteral("this is not a number from %1 to 1").arg(MinTemplateFraction));
    }
    if (kind == DefaultWidthKindFixed && value < 1) {
        return layoutFault(memberPath(kWidth, kWidthValue), QStringLiteral("this is less than one pixel"));
    }
    // 1 is the default. Only a template that uses it needs an entry for it.
    const bool usesIndex = kind == DefaultWidthKindPreset || width.value(kPresetIndex).toInt() > 0;
    if (usesIndex && width.value(kPresetIndex).toInt(1) >= layout.value(kPresets).toArray().size()) {
        return layoutFault(memberPath(kWidth, kPresetIndex), QStringLiteral("no such entry in '%1'").arg(kPresets));
    }
    return {};
}

std::expected<void, LayoutFault> checkAlgorithm(const QJsonObject& layout, const QJsonObject& current)
{
    static const QList<Member> settings = settingMembers();
    for (auto it = layout.begin(); it != layout.end(); ++it) {
        const auto member = std::find_if(settings.cbegin(), settings.cend(), [&it](const Member& candidate) {
            return candidate.name == it.key();
        });
        if (member != settings.cend()) {
            if (Checked checked = member->check(*it, it.key()); !checked) {
                return checked;
            }
            continue;
        }
        if (current.value(it.key()) == *it) {
            continue;
        }
        static const QList<Member> all = zoneLayoutMembers();
        const bool isKnown = std::any_of(all.cbegin(), all.cend(), [&it](const Member& candidate) {
            return candidate.name == it.key();
        });
        return std::unexpected(LayoutFault{
            .message = isKnown ? QStringLiteral("'%1' of an algorithm cannot change").arg(it.key())
                               : QStringLiteral("no member '%1' here").arg(it.key()),
            .path = it.key(),
            .isReadOnly = isKnown,
        });
    }
    return {};
}

std::expected<LayoutFlags, LayoutFault> readFlags(const QJsonObject& flags, const QString& kind)
{
    LayoutFlags result;
    for (auto it = flags.begin(); it != flags.end(); ++it) {
        const QString name = it.key();
        const bool isHidden = name == QLatin1StringView("hidden");
        const bool isAutoAssign = name == QLatin1StringView("autoAssign");
        if (!isHidden && !isAutoAssign && name != QLatin1StringView("aspectRatio")) {
            return layoutFault(name, QStringLiteral("no switch '%1'").arg(name));
        }
        if (kind == LayoutKind::Template || (kind == LayoutKind::Algorithm && !isHidden)) {
            return layoutFault(name, QStringLiteral("the kind '%1' has no '%2'").arg(kind, name));
        }
        if (isHidden || isAutoAssign) {
            if (Checked checked = boolean()(*it, name); !checked) {
                return std::unexpected(checked.error());
            }
            (isHidden ? result.hidden : result.autoAssign) = it->toBool();
            continue;
        }
        const std::optional<AspectRatioClass> known = aspectRatioClass(*it);
        if (!known || !it->isString()) {
            return layoutFault(name, QStringLiteral("no such class of screens"));
        }
        result.aspectRatio = static_cast<int>(*known);
    }
    return result;
}

} // namespace PhosphorPlacementIpc
