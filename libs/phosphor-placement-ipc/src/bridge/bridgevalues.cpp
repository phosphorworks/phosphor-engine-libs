// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementIpc/BridgeValues.h>

#include <PhosphorProtocol/AutotileTypes.h>
#include <PhosphorProtocol/BridgeTypes.h>
#include <PhosphorProtocol/DragTypes.h>
#include <PhosphorProtocol/NavigationTypes.h>
#include <PhosphorProtocol/WindowTypes.h>
#include <PhosphorProtocol/ZoneTypes.h>

#include <QByteArray>
#include <QDBusVariant>
#include <QHash>
#include <QJsonObject>
#include <QLatin1StringView>
#include <QList>
#include <QMetaType>
#include <QRect>
#include <QStringList>
#include <QVariantMap>

#include <cmath>
#include <limits>
#include <tuple>
#include <type_traits>

namespace PhosphorPlacementIpc {

using namespace PhosphorProtocol;

namespace {

constexpr QLatin1StringView kType("t");
constexpr QLatin1StringView kValue("v");
constexpr QLatin1StringView kDescriptor("fd");
constexpr QLatin1StringView kToken("token");
constexpr QLatin1StringView kDescriptorIndex("index");
constexpr QLatin1StringView kNotANumber("nan");
constexpr QLatin1StringView kInfinity("inf");
constexpr QLatin1StringView kMinusInfinity("-inf");

QJsonObject tagged(QLatin1StringView type, const QJsonValue& value)
{
    return {{kType, QString(type)}, {kValue, value}};
}

// ── The fields of the structs ──

template<typename Struct, typename Member>
struct Field
{
    QLatin1StringView name;
    Member Struct::* member;
};
template<typename Struct, typename Member>
constexpr Field<Struct, Member> field(const char* name, Member Struct::* member)
{
    return {QLatin1StringView(name), member};
}

/// The fields of a type that registerWireTypes() registers. A new field that is
/// not here fails the test of the wire types.
template<typename Struct>
struct Fields;

template<typename T>
concept WireStruct = requires { Fields<T>::list; };

template<typename T>
constexpr auto placeFields()
{
    return std::tuple(field("x", &T::x), field("y", &T::y), field("width", &T::width), field("height", &T::height));
}

template<>
struct Fields<WindowGeometryEntry>
{
    using T = WindowGeometryEntry;
    static constexpr auto list =
        std::tuple_cat(placeFields<T>(), std::tuple(field("windowId", &T::windowId), field("screenId", &T::screenId)));
};
template<>
struct Fields<TileRequestEntry>
{
    using T = TileRequestEntry;
    static constexpr auto list = std::tuple_cat(
        placeFields<T>(),
        std::tuple(field("windowId", &T::windowId), field("zoneId", &T::zoneId), field("screenId", &T::screenId),
                   field("monocle", &T::monocle), field("floating", &T::floating),
                   field("windowedFullscreen", &T::windowedFullscreen), field("maximizedToEdges", &T::maximizedToEdges),
                   field("stacking", &T::stacking), field("scrollEdge", &T::scrollEdge),
                   field("viewDelta", &T::viewDelta), field("visualX", &T::visualX), field("visualY", &T::visualY),
                   field("hasVisualPos", &T::hasVisualPos), field("tabFrom", &T::tabFrom),
                   field("viewImmediate", &T::viewImmediate)));
};
template<>
struct Fields<SnapAllResultEntry>
{
    using T = SnapAllResultEntry;
    static constexpr auto list =
        std::tuple_cat(placeFields<T>(),
                       std::tuple(field("windowId", &T::windowId), field("targetZoneId", &T::targetZoneId),
                                  field("sourceZoneId", &T::sourceZoneId)));
};
template<>
struct Fields<SnapConfirmationEntry>
{
    using T = SnapConfirmationEntry;
    static constexpr auto list = std::tuple(field("windowId", &T::windowId), field("zoneId", &T::zoneId),
                                            field("screenId", &T::screenId), field("isRestore", &T::isRestore));
};
template<>
struct Fields<WindowOpenedEntry>
{
    using T = WindowOpenedEntry;
    // Not focusEligible, which the engine sets from the method that the entry came by.
    static constexpr auto list = std::tuple(field("windowId", &T::windowId), field("screenId", &T::screenId),
                                            field("minWidth", &T::minWidth), field("minHeight", &T::minHeight));
};
template<>
struct Fields<WindowStateEntry>
{
    using T = WindowStateEntry;
    static constexpr auto list =
        std::tuple(field("windowId", &T::windowId), field("zoneId", &T::zoneId), field("screenId", &T::screenId),
                   field("isFloating", &T::isFloating), field("changeType", &T::changeType),
                   field("zoneIds", &T::zoneIds), field("isSticky", &T::isSticky));
};
template<>
struct Fields<UnfloatRestoreResult>
{
    using T = UnfloatRestoreResult;
    static constexpr auto list = std::tuple_cat(
        placeFields<T>(),
        std::tuple(field("found", &T::found), field("zoneIds", &T::zoneIds), field("screenName", &T::screenName)));
};
template<>
struct Fields<OutputSettleRow>
{
    using T = OutputSettleRow;
    static constexpr auto list = std::tuple_cat(
        placeFields<T>(),
        std::tuple(field("windowId", &T::windowId), field("outputUuid", &T::outputUuid),
                   field("screenId", &T::screenId), field("sourceScreenId", &T::sourceScreenId),
                   field("sourceConnected", &T::sourceConnected), field("baseX", &T::baseX), field("baseY", &T::baseY),
                   field("baseWidth", &T::baseWidth), field("baseHeight", &T::baseHeight),
                   field("moveResizeCount", &T::moveResizeCount), field("maximizeMode", &T::maximizeMode),
                   field("quickTileMode", &T::quickTileMode), field("fullscreen", &T::fullscreen),
                   field("kwinOnly", &T::kwinOnly), field("placeableNow", &T::placeableNow), field("hasS0", &T::hasS0),
                   field("s0Uuid", &T::s0Uuid), field("s0ScreenId", &T::s0ScreenId),
                   field("s0MoveResizeCount", &T::s0MoveResizeCount), field("s0MaximizeMode", &T::s0MaximizeMode),
                   field("s0QuickTileMode", &T::s0QuickTileMode), field("s0Fullscreen", &T::s0Fullscreen),
                   field("s0X", &T::s0X), field("s0Y", &T::s0Y), field("s0Width", &T::s0Width),
                   field("s0Height", &T::s0Height)));
};
template<>
struct Fields<OutputSettleVerdict>
{
    using T = OutputSettleVerdict;
    static constexpr auto list =
        std::tuple(field("windowId", &T::windowId), field("verdict", &T::verdict), field("screenId", &T::screenId));
};
template<>
struct Fields<ZoneGeometryRect>
{
    static constexpr auto list = placeFields<ZoneGeometryRect>();
};
template<>
struct Fields<EmptyZoneEntry>
{
    using T = EmptyZoneEntry;
    static constexpr auto list = std::tuple_cat(
        placeFields<T>(),
        std::tuple(field("zoneId", &T::zoneId), field("borderWidth", &T::borderWidth),
                   field("borderRadius", &T::borderRadius), field("useCustomColors", &T::useCustomColors),
                   field("highlightColor", &T::highlightColor), field("inactiveColor", &T::inactiveColor),
                   field("borderColor", &T::borderColor), field("activeOpacity", &T::activeOpacity),
                   field("inactiveOpacity", &T::inactiveOpacity)));
};
template<>
struct Fields<SnapAssistCandidate>
{
    using T = SnapAssistCandidate;
    static constexpr auto list =
        std::tuple(field("windowId", &T::windowId), field("compositorHandle", &T::compositorHandle),
                   field("icon", &T::icon), field("caption", &T::caption));
};
template<>
struct Fields<NamedZoneGeometry>
{
    using T = NamedZoneGeometry;
    static constexpr auto list = std::tuple_cat(placeFields<T>(), std::tuple(field("zoneId", &T::zoneId)));
};
template<>
struct Fields<AlgorithmInfoEntry>
{
    using T = AlgorithmInfoEntry;
    static constexpr auto list = std::tuple(
        field("id", &T::id), field("name", &T::name), field("description", &T::description),
        field("supportsMasterCount", &T::supportsMasterCount), field("supportsSplitRatio", &T::supportsSplitRatio),
        field("centerLayout", &T::centerLayout), field("producesOverlappingZones", &T::producesOverlappingZones),
        field("defaultSplitRatio", &T::defaultSplitRatio), field("defaultMaxWindows", &T::defaultMaxWindows),
        field("isScripted", &T::isScripted), field("zoneNumberDisplay", &T::zoneNumberDisplay),
        field("isUserScript", &T::isUserScript), field("supportsMemory", &T::supportsMemory),
        field("supportsSingleWindow", &T::supportsSingleWindow));
};
template<>
struct Fields<BridgeRegistrationResult>
{
    using T = BridgeRegistrationResult;
    static constexpr auto list = std::tuple(field("apiVersion", &T::apiVersion), field("bridgeName", &T::bridgeName),
                                            field("sessionId", &T::sessionId));
};
template<>
struct Fields<MoveTargetResult>
{
    using T = MoveTargetResult;
    static constexpr auto list = std::tuple_cat(
        placeFields<T>(),
        std::tuple(field("success", &T::success), field("reason", &T::reason), field("zoneId", &T::zoneId),
                   field("sourceZoneId", &T::sourceZoneId), field("screenName", &T::screenName)));
};
template<>
struct Fields<FocusTargetResult>
{
    using T = FocusTargetResult;
    static constexpr auto list =
        std::tuple(field("success", &T::success), field("reason", &T::reason),
                   field("windowIdToActivate", &T::windowIdToActivate), field("sourceZoneId", &T::sourceZoneId),
                   field("targetZoneId", &T::targetZoneId), field("screenName", &T::screenName));
};
template<>
struct Fields<CycleTargetResult>
{
    using T = CycleTargetResult;
    static constexpr auto list = std::tuple(field("success", &T::success), field("reason", &T::reason),
                                            field("windowIdToActivate", &T::windowIdToActivate),
                                            field("zoneId", &T::zoneId), field("screenName", &T::screenName));
};
template<>
struct Fields<SwapTargetResult>
{
    using T = SwapTargetResult;
    static constexpr auto list =
        std::tuple(field("success", &T::success), field("reason", &T::reason), field("windowId1", &T::windowId1),
                   field("x1", &T::x1), field("y1", &T::y1), field("w1", &T::w1), field("h1", &T::h1),
                   field("zoneId1", &T::zoneId1), field("windowId2", &T::windowId2), field("x2", &T::x2),
                   field("y2", &T::y2), field("w2", &T::w2), field("h2", &T::h2), field("zoneId2", &T::zoneId2),
                   field("screenName", &T::screenName), field("sourceZoneId", &T::sourceZoneId),
                   field("targetZoneId", &T::targetZoneId), field("screenName2", &T::screenName2));
};
template<>
struct Fields<RestoreTargetResult>
{
    using T = RestoreTargetResult;
    static constexpr auto list =
        std::tuple_cat(placeFields<T>(), std::tuple(field("success", &T::success), field("found", &T::found)));
};
template<>
struct Fields<PreTileGeometryEntry>
{
    using T = PreTileGeometryEntry;
    static constexpr auto list = std::tuple_cat(
        placeFields<T>(),
        std::tuple(field("appId", &T::appId), field("screenId", &T::screenId), field("windowId", &T::windowId)));
};
template<>
struct Fields<DragPolicy>
{
    using T = DragPolicy;
    static constexpr auto list =
        std::tuple(field("streamDragMoved", &T::streamDragMoved), field("showOverlay", &T::showOverlay),
                   field("grabKeyboard", &T::grabKeyboard), field("captureGeometry", &T::captureGeometry),
                   field("immediateFloatOnStart", &T::immediateFloatOnStart), field("screenId", &T::screenId),
                   field("bypassReason", &T::bypassReason));
};
template<>
struct Fields<DragOutcome>
{
    using T = DragOutcome;
    static constexpr auto list = std::tuple_cat(
        placeFields<T>(),
        std::tuple(field("action", &T::action), field("windowId", &T::windowId),
                   field("targetScreenId", &T::targetScreenId), field("zoneId", &T::zoneId),
                   field("skipAnimation", &T::skipAnimation), field("requestSnapAssist", &T::requestSnapAssist),
                   field("emptyZones", &T::emptyZones)));
};

// ── One value ──

QJsonValue write(bool value)
{
    return value;
}
QJsonValue write(int value)
{
    return value;
}
QJsonValue write(const QString& value)
{
    return value;
}
QJsonValue write(double value)
{
    // JSON has only finite numbers.
    if (std::isfinite(value)) {
        return value;
    }
    return QString(std::isnan(value) ? kNotANumber : value > 0 ? kInfinity : kMinusInfinity);
}
QJsonValue write(uint value)
{
    return static_cast<qint64>(value);
}
QJsonValue write(qlonglong value)
{
    return QString::number(value);
}
QJsonValue write(qulonglong value)
{
    return QString::number(value);
}
QJsonValue write(const QByteArray& value)
{
    return QString::fromLatin1(value.toBase64());
}
QJsonValue write(const QStringList& value)
{
    return QJsonArray::fromStringList(value);
}
QJsonValue write(const QRect& value)
{
    return QJsonArray{value.x(), value.y(), value.width(), value.height()};
}
// As on D-Bus, so that the text of an unknown reason has one meaning.
QJsonValue write(DragBypassReason value)
{
    return toWireString(value);
}
QJsonValue write(DragOutcome::Action value)
{
    return static_cast<int>(value);
}
template<WireStruct T>
QJsonValue write(const T& value);
template<WireStruct T>
QJsonValue write(const QList<T>& values)
{
    QJsonArray array;
    for (const T& value : values) {
        array.append(write(value));
    }
    return array;
}
template<WireStruct T>
QJsonValue write(const T& value)
{
    static const T defaults{};
    QJsonObject object;
    const auto add = [&]<typename Member>(const Field<T, Member>& field) {
        const QJsonValue written = write(value.*field.member);
        if (written != write(defaults.*field.member)) {
            object.insert(field.name, written);
        }
    };
    std::apply(
        [&](const auto&... fields) {
            (add(fields), ...);
        },
        Fields<T>::list);
    return object;
}

bool readWhole(const QJsonValue& json, double minimum, double maximum, double& value)
{
    if (!json.isDouble()) {
        return false;
    }
    value = json.toDouble();
    return value >= minimum && value <= maximum && value == std::trunc(value);
}

bool read(const QJsonValue& json, bool& value)
{
    value = json.toBool();
    return json.isBool();
}
bool read(const QJsonValue& json, int& value)
{
    double number = 0;
    if (!readWhole(json, std::numeric_limits<int>::min(), std::numeric_limits<int>::max(), number)) {
        return false;
    }
    value = static_cast<int>(number);
    return true;
}
bool read(const QJsonValue& json, QString& value)
{
    value = json.toString();
    return json.isString();
}
bool read(const QJsonValue& json, double& value)
{
    if (json.isDouble()) {
        value = json.toDouble();
        return true;
    }
    const QString word = json.toString();
    if (word == kNotANumber) {
        value = std::numeric_limits<double>::quiet_NaN();
    } else if (word == kInfinity || word == kMinusInfinity) {
        value = word == kInfinity ? std::numeric_limits<double>::infinity() : -std::numeric_limits<double>::infinity();
    } else {
        return false;
    }
    return true;
}
bool read(const QJsonValue& json, uint& value)
{
    double number = 0;
    if (!readWhole(json, 0, std::numeric_limits<uint>::max(), number)) {
        return false;
    }
    value = static_cast<uint>(number);
    return true;
}
bool read(const QJsonValue& json, qlonglong& value)
{
    bool isNumber = false;
    value = json.toString().toLongLong(&isNumber);
    return isNumber;
}
bool read(const QJsonValue& json, qulonglong& value)
{
    // QString also takes a sign here.
    const QString text = json.toString();
    bool isNumber = false;
    value = text.toULongLong(&isNumber);
    return isNumber && !text.startsWith(u'-');
}
bool read(const QJsonValue& json, QByteArray& value)
{
    if (!json.isString()) {
        return false;
    }
    auto decoded = QByteArray::fromBase64Encoding(json.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    value = std::move(decoded.decoded);
    return decoded.decodingStatus == QByteArray::Base64DecodingStatus::Ok;
}
bool read(const QJsonValue& json, QStringList& value)
{
    if (!json.isArray()) {
        return false;
    }
    const QJsonArray array = json.toArray();
    value.clear();
    value.reserve(array.size());
    for (const QJsonValue& item : array) {
        if (!item.isString()) {
            return false;
        }
        value.append(item.toString());
    }
    return true;
}
bool read(const QJsonValue& json, QRect& value)
{
    const QJsonArray array = json.toArray();
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    if (array.size() != 4 || !read(array.at(0), x) || !read(array.at(1), y) || !read(array.at(2), width)
        || !read(array.at(3), height)) {
        return false;
    }
    value = QRect(x, y, width, height);
    return true;
}
bool read(const QJsonValue& json, DragBypassReason& value)
{
    value = bypassReasonFromWireString(json.toString());
    return json.isString();
}
// As on D-Bus, the user of it checks the number (DragOutcome::validationError()).
bool read(const QJsonValue& json, DragOutcome::Action& value)
{
    int number = 0;
    if (!read(json, number)) {
        return false;
    }
    value = static_cast<DragOutcome::Action>(number);
    return true;
}
template<WireStruct T>
bool read(const QJsonValue& json, T& value);
template<WireStruct T>
bool read(const QJsonValue& json, QList<T>& values)
{
    if (!json.isArray()) {
        return false;
    }
    const QJsonArray array = json.toArray();
    values.clear();
    values.reserve(array.size());
    for (const QJsonValue& item : array) {
        T value;
        if (!read(item, value)) {
            return false;
        }
        values.append(std::move(value));
    }
    return true;
}
template<WireStruct T>
bool read(const QJsonValue& json, T& value)
{
    if (!json.isObject()) {
        return false;
    }
    const QJsonObject object = json.toObject();
    value = T{};
    const auto take = [&]<typename Member>(const Field<T, Member>& field) {
        const auto found = object.constFind(field.name);
        return found == object.constEnd() || read(*found, value.*field.member);
    };
    return std::apply(
        [&](const auto&... fields) {
            return (take(fields) && ...);
        },
        Fields<T>::list);
}

// ── The types with a name ──

std::optional<QJsonValue> writeList(const QVariant& value)
{
    const std::expected<QJsonArray, int> array = bridgeValuesToJson(value.toList());
    return array ? std::optional<QJsonValue>(*array) : std::nullopt;
}
std::optional<QVariant> readList(const QJsonValue& json)
{
    if (!json.isArray()) {
        return std::nullopt;
    }
    const std::expected<QVariantList, int> values = bridgeValuesFromJson(json.toArray());
    return values ? std::optional<QVariant>(*values) : std::nullopt;
}
std::optional<QJsonValue> writeMap(const QVariant& value)
{
    const QVariantMap map = value.toMap();
    QJsonObject object;
    for (const auto& [key, member] : map.asKeyValueRange()) {
        const std::optional<QJsonValue> written = bridgeValueToJson(member);
        if (!written) {
            return std::nullopt;
        }
        object.insert(key, *written);
    }
    return object;
}
std::optional<QVariant> readMap(const QJsonValue& json)
{
    if (!json.isObject()) {
        return std::nullopt;
    }
    QVariantMap map;
    const QJsonObject object = json.toObject();
    for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
        const std::optional<QVariant> member = bridgeValueFromJson(it.value());
        if (!member) {
            return std::nullopt;
        }
        map.insert(it.key(), *member);
    }
    return map;
}

struct Codec
{
    QLatin1StringView name;
    QMetaType type;
    std::optional<QJsonValue> (*write)(const QVariant&);
    std::optional<QVariant> (*read)(const QJsonValue&);
};

template<typename T>
Codec codec(const char* name)
{
    return {QLatin1StringView(name), QMetaType::fromType<T>(),
            [](const QVariant& value) -> std::optional<QJsonValue> {
                return write(value.value<T>());
            },
            [](const QJsonValue& json) -> std::optional<QVariant> {
                T value{};
                return read(json, value) ? std::optional(QVariant::fromValue(value)) : std::nullopt;
            }};
}

const QList<Codec>& codecs()
{
    static const QList<Codec> list{
        codec<double>("double"),
        codec<uint>("uint"),
        codec<qlonglong>("int64"),
        codec<qulonglong>("uint64"),
        codec<QByteArray>("bytes"),
        codec<QStringList>("strings"),
        codec<QRect>("rect"),
        {QLatin1StringView("list"), QMetaType::fromType<QVariantList>(), &writeList, &readList},
        {QLatin1StringView("map"), QMetaType::fromType<QVariantMap>(), &writeMap, &readMap},
        codec<WindowGeometryEntry>("WindowGeometryEntry"),
        codec<WindowGeometryList>("WindowGeometryList"),
        codec<TileRequestEntry>("TileRequestEntry"),
        codec<TileRequestList>("TileRequestList"),
        codec<SnapAllResultEntry>("SnapAllResultEntry"),
        codec<SnapAllResultList>("SnapAllResultList"),
        codec<SnapConfirmationEntry>("SnapConfirmationEntry"),
        codec<SnapConfirmationList>("SnapConfirmationList"),
        codec<WindowOpenedEntry>("WindowOpenedEntry"),
        codec<WindowOpenedList>("WindowOpenedList"),
        codec<WindowStateEntry>("WindowStateEntry"),
        codec<WindowStateList>("WindowStateList"),
        codec<UnfloatRestoreResult>("UnfloatRestoreResult"),
        codec<OutputSettleRow>("OutputSettleRow"),
        codec<OutputSettleRowList>("OutputSettleRowList"),
        codec<OutputSettleVerdict>("OutputSettleVerdict"),
        codec<OutputSettleVerdictList>("OutputSettleVerdictList"),
        codec<ZoneGeometryRect>("ZoneGeometryRect"),
        codec<ZoneGeometryList>("ZoneGeometryList"),
        codec<EmptyZoneEntry>("EmptyZoneEntry"),
        codec<EmptyZoneList>("EmptyZoneList"),
        codec<SnapAssistCandidate>("SnapAssistCandidate"),
        codec<SnapAssistCandidateList>("SnapAssistCandidateList"),
        codec<NamedZoneGeometry>("NamedZoneGeometry"),
        codec<NamedZoneGeometryList>("NamedZoneGeometryList"),
        codec<AlgorithmInfoEntry>("AlgorithmInfoEntry"),
        codec<AlgorithmInfoList>("AlgorithmInfoList"),
        codec<BridgeRegistrationResult>("BridgeRegistrationResult"),
        codec<MoveTargetResult>("MoveTargetResult"),
        codec<FocusTargetResult>("FocusTargetResult"),
        codec<CycleTargetResult>("CycleTargetResult"),
        codec<SwapTargetResult>("SwapTargetResult"),
        codec<RestoreTargetResult>("RestoreTargetResult"),
        codec<PreTileGeometryEntry>("PreTileGeometryEntry"),
        codec<PreTileGeometryList>("PreTileGeometryList"),
        codec<DragPolicy>("DragPolicy"),
        codec<DragOutcome>("DragOutcome"),
    };
    return list;
}

const Codec* codecOf(QMetaType type)
{
    static const QHash<int, const Codec*> byType = [] {
        QHash<int, const Codec*> hash;
        for (const Codec& codec : codecs()) {
            hash.insert(codec.type.id(), &codec);
        }
        return hash;
    }();
    return byType.value(type.id());
}
const Codec* codecOf(const QString& name)
{
    static const QHash<QString, const Codec*> byName = [] {
        QHash<QString, const Codec*> hash;
        for (const Codec& codec : codecs()) {
            hash.insert(QString(codec.name), &codec);
        }
        return hash;
    }();
    return byName.value(name);
}

} // namespace

std::optional<QJsonValue> bridgeValueToJson(const QVariant& value)
{
    switch (value.typeId()) {
    case QMetaType::UnknownType:
        return QJsonValue(QJsonValue::Null);
    case QMetaType::Bool:
        return write(value.toBool());
    case QMetaType::QString:
        return write(value.toString());
    case QMetaType::SChar:
    case QMetaType::UChar:
    case QMetaType::Short:
    case QMetaType::UShort:
    case QMetaType::Int:
        return write(value.toInt());
    case QMetaType::Long:
        return tagged(QLatin1StringView("int64"), write(value.toLongLong()));
    case QMetaType::ULong:
        return tagged(QLatin1StringView("uint64"), write(value.toULongLong()));
    case QMetaType::Float:
        return tagged(QLatin1StringView("double"), write(value.toDouble()));
    default:
        break;
    }
    if (value.metaType() == QMetaType::fromType<QDBusVariant>()) {
        return bridgeValueToJson(value.value<QDBusVariant>().variant());
    }
    if (const Codec* const codec = codecOf(value.metaType())) {
        if (const std::optional<QJsonValue> written = codec->write(value)) {
            return tagged(codec->name, *written);
        }
    }
    return std::nullopt;
}

std::optional<QVariant> bridgeValueFromJson(const QJsonValue& json)
{
    switch (json.type()) {
    case QJsonValue::Null:
        return QVariant();
    case QJsonValue::Bool:
        return json.toBool();
    case QJsonValue::String:
        return json.toString();
    case QJsonValue::Double: {
        int number = 0;
        return read(json, number) ? std::optional<QVariant>(number) : std::nullopt;
    }
    case QJsonValue::Object: {
        const QJsonObject object = json.toObject();
        const Codec* const codec = codecOf(object.value(kType).toString());
        return codec ? codec->read(object.value(kValue)) : std::nullopt;
    }
    case QJsonValue::Array:
    case QJsonValue::Undefined:
        break;
    }
    return std::nullopt;
}

std::expected<QJsonArray, int> bridgeValuesToJson(const QVariantList& values)
{
    QJsonArray array;
    for (const QVariant& value : values) {
        const std::optional<QJsonValue> written = bridgeValueToJson(value);
        if (!written) {
            return std::unexpected(static_cast<int>(array.size()));
        }
        array.append(*written);
    }
    return array;
}

std::expected<QVariantList, int> bridgeValuesFromJson(const QJsonArray& json)
{
    QVariantList values;
    values.reserve(json.size());
    for (const QJsonValue& item : json) {
        const std::optional<QVariant> value = bridgeValueFromJson(item);
        if (!value) {
            return std::unexpected(static_cast<int>(values.size()));
        }
        values.append(*value);
    }
    return values;
}

QJsonValue BridgeDescriptor::toJson() const
{
    return tagged(kDescriptor, QJsonObject{{kToken, token}, {kDescriptorIndex, index}});
}

std::optional<BridgeDescriptor> BridgeDescriptor::fromJson(const QJsonValue& json)
{
    const QJsonObject object = json.toObject();
    if (object.value(kType) != QJsonValue(QString(kDescriptor))) {
        return std::nullopt;
    }
    const QJsonObject value = object.value(kValue).toObject();
    BridgeDescriptor descriptor{.token = value.value(kToken).toString()};
    if (descriptor.token.isEmpty() || !read(value.value(kDescriptorIndex), descriptor.index) || descriptor.index < 0) {
        return std::nullopt;
    }
    return descriptor;
}

} // namespace PhosphorPlacementIpc
