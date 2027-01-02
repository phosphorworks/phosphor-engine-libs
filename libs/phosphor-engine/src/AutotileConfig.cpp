// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/AutotileContractTypes.h>

#include <QLoggingCategory>
#include <QRegularExpression>

#include <algorithm>

namespace PhosphorEngine {

namespace {

Q_LOGGING_CATEGORY(lcAutotileConfig, "org.phosphor.engine.autotileconfig")

QString insertPositionToString(AutotileConfig::InsertPosition pos)
{
    using namespace AutotileJsonValues;
    switch (pos) {
    case AutotileConfig::InsertPosition::AfterFocused:
        return InsertAfterFocused;
    case AutotileConfig::InsertPosition::AsMaster:
        return InsertAsMaster;
    case AutotileConfig::InsertPosition::End:
    default:
        return InsertEnd;
    }
}

AutotileConfig::InsertPosition stringToInsertPosition(const QString& str)
{
    using namespace AutotileJsonValues;
    if (str == InsertAfterFocused) {
        return AutotileConfig::InsertPosition::AfterFocused;
    }
    if (str == InsertAsMaster) {
        return AutotileConfig::InsertPosition::AsMaster;
    }
    return AutotileConfig::InsertPosition::End;
}

QString overflowBehaviorToString(AutotileOverflowBehavior behavior)
{
    using namespace AutotileJsonValues;
    switch (behavior) {
    case AutotileOverflowBehavior::Unlimited:
        return OverflowUnlimited;
    case AutotileOverflowBehavior::NextScreen:
        return OverflowNextScreen;
    case AutotileOverflowBehavior::NextDesktop:
        return OverflowNextDesktop;
    case AutotileOverflowBehavior::NextScreenThenDesktop:
        return OverflowNextScreenThenDesktop;
    case AutotileOverflowBehavior::Float:
    default:
        return OverflowFloat;
    }
}

AutotileOverflowBehavior stringToOverflowBehavior(const QString& str)
{
    using namespace AutotileJsonValues;
    if (str == OverflowUnlimited) {
        return AutotileOverflowBehavior::Unlimited;
    }
    if (str == OverflowNextScreen) {
        return AutotileOverflowBehavior::NextScreen;
    }
    if (str == OverflowNextDesktop) {
        return AutotileOverflowBehavior::NextDesktop;
    }
    if (str == OverflowNextScreenThenDesktop) {
        return AutotileOverflowBehavior::NextScreenThenDesktop;
    }
    return AutotileOverflowBehavior::Float;
}

} // namespace

QHash<QString, AlgorithmSettings> AutotileConfig::perAlgoFromVariantMap(const QVariantMap& map)
{
    using namespace AutotileDefaults;
    static const QRegularExpression validAlgoId(QStringLiteral("^[a-zA-Z0-9_:/-]+$"));
    static constexpr int MaxEntries = 100;

    QHash<QString, AlgorithmSettings> result;
    int count = 0;
    for (auto it = map.constBegin(); it != map.constEnd(); ++it, ++count) {
        if (count >= MaxEntries) {
            qCWarning(lcAutotileConfig) << "perAlgoFromVariantMap: max entries reached (" << MaxEntries
                                        << "), dropping remaining" << (map.size() - MaxEntries) << "entries";
            break;
        }
        if (!validAlgoId.match(it.key()).hasMatch()) {
            continue;
        }
        // Drop the reserved no-algorithm token (matches PhosphorZones::NoTilingAlgorithm).
        if (it.key() == NoTilingAlgorithm) {
            qCDebug(lcAutotileConfig) << "perAlgoFromVariantMap: dropping the reserved no-algorithm key" << it.key();
            continue;
        }
        const QVariantMap entry = it.value().toMap();
        const QVariant ratioVar = entry.value(AutotileJsonKeys::SplitRatio);
        const qreal ratio =
            std::clamp(ratioVar.isValid() ? ratioVar.toDouble() : DefaultSplitRatio, MinSplitRatio, MaxSplitRatio);
        const QVariant mcVar = entry.value(AutotileJsonKeys::MasterCount);
        const int masterCount =
            std::clamp(mcVar.isValid() ? mcVar.toInt() : DefaultMasterCount, MinMasterCount, MaxMasterCount);
        const QVariant mwVar = entry.value(AutotileJsonKeys::MaxWindows);
        const int maxWindows =
            std::clamp(mwVar.isValid() ? mwVar.toInt() : DefaultMaxWindows, MinMaxWindows, MaxMaxWindows);
        AlgorithmSettings settings;
        settings.splitRatio = ratio;
        settings.masterCount = masterCount;
        settings.maxWindows = maxWindows;
        const QVariant customVar = entry.value(AutotileJsonKeys::CustomParams);
        if (customVar.isValid() && customVar.typeId() == QMetaType::QVariantMap) {
            settings.customParams = customVar.toMap();
        }
        result[it.key()] = settings;
    }
    return result;
}

QVariantMap AutotileConfig::perAlgoToVariantMap(const QHash<QString, AlgorithmSettings>& hash)
{
    QVariantMap result;
    for (auto it = hash.constBegin(); it != hash.constEnd(); ++it) {
        QVariantMap entry;
        entry[AutotileJsonKeys::SplitRatio] = it.value().splitRatio;
        entry[AutotileJsonKeys::MasterCount] = it.value().masterCount;
        entry[AutotileJsonKeys::MaxWindows] = it.value().maxWindows;
        if (!it.value().customParams.isEmpty()) {
            entry[AutotileJsonKeys::CustomParams] = it.value().customParams;
        }
        result[it.key()] = entry;
    }
    return result;
}

bool AutotileConfig::operator==(const AutotileConfig& other) const
{
    return algorithmId == other.algorithmId && qFuzzyCompare(1.0 + splitRatio, 1.0 + other.splitRatio)
        && qFuzzyCompare(1.0 + splitRatioStep, 1.0 + other.splitRatioStep) && masterCount == other.masterCount
        && savedAlgorithmSettings == other.savedAlgorithmSettings && innerGap == other.innerGap
        && outerGap == other.outerGap && usePerSideOuterGap == other.usePerSideOuterGap
        && outerGapTop == other.outerGapTop && outerGapBottom == other.outerGapBottom
        && outerGapLeft == other.outerGapLeft && outerGapRight == other.outerGapRight
        && insertPosition == other.insertPosition && focusFollowsMouse == other.focusFollowsMouse
        && focusNewWindows == other.focusNewWindows && smartGaps == other.smartGaps
        && respectMinimumSize == other.respectMinimumSize && maxWindows == other.maxWindows
        && overflowBehavior == other.overflowBehavior && singleWindowAspect == other.singleWindowAspect;
}

bool AutotileConfig::operator!=(const AutotileConfig& other) const
{
    return !(*this == other);
}

QJsonObject AutotileConfig::toJson() const
{
    using namespace AutotileJsonKeys;
    QJsonObject json;
    json[AlgorithmId] = algorithmId;
    json[SplitRatio] = splitRatio;
    json[SplitRatioStep] = splitRatioStep;
    json[MasterCount] = masterCount;
    if (!savedAlgorithmSettings.isEmpty()) {
        const auto varMap = perAlgoToVariantMap(savedAlgorithmSettings);
        json[PerAlgorithmSettings] = QJsonObject::fromVariantMap(varMap);
    }
    json[InnerGap] = innerGap;
    json[OuterGap] = outerGap;
    json[AutotileJsonKeys::UsePerSideOuterGap] = usePerSideOuterGap;
    json[AutotileJsonKeys::OuterGapTop] = outerGapTop;
    json[AutotileJsonKeys::OuterGapBottom] = outerGapBottom;
    json[AutotileJsonKeys::OuterGapLeft] = outerGapLeft;
    json[AutotileJsonKeys::OuterGapRight] = outerGapRight;
    json[AutotileJsonKeys::InsertPosition] = insertPositionToString(insertPosition);
    json[FocusFollowsMouse] = focusFollowsMouse;
    json[FocusNewWindows] = focusNewWindows;
    json[SmartGaps] = smartGaps;
    json[RespectMinimumSize] = respectMinimumSize;
    json[MaxWindows] = maxWindows;
    json[OverflowBehavior] = overflowBehaviorToString(overflowBehavior);
    json[AutotileJsonKeys::SingleWindowAspect] = static_cast<int>(singleWindowAspect);
    return json;
}

AutotileConfig AutotileConfig::fromJson(const QJsonObject& json)
{
    using namespace AutotileDefaults;
    using namespace AutotileJsonKeys;
    AutotileConfig config;

    if (json.contains(AlgorithmId)) {
        config.algorithmId = json[AlgorithmId].toString(config.algorithmId);
    }
    if (json.contains(SplitRatio)) {
        config.splitRatio = json[SplitRatio].toDouble(config.splitRatio);
        config.splitRatio = std::clamp(config.splitRatio, MinSplitRatio, MaxSplitRatio);
    }
    if (json.contains(SplitRatioStep)) {
        config.splitRatioStep = json[SplitRatioStep].toDouble(config.splitRatioStep);
        config.splitRatioStep = std::clamp(config.splitRatioStep, MinSplitRatioStep, MaxSplitRatioStep);
    }
    if (json.contains(MasterCount)) {
        config.masterCount = json[MasterCount].toInt(config.masterCount);
        config.masterCount = std::clamp(config.masterCount, MinMasterCount, MaxMasterCount);
    }
    if (json.contains(PerAlgorithmSettings)) {
        const QJsonObject perAlgo = json[PerAlgorithmSettings].toObject();
        config.savedAlgorithmSettings = perAlgoFromVariantMap(perAlgo.toVariantMap());
    }
    if (json.contains(InnerGap)) {
        config.innerGap = json[InnerGap].toInt(config.innerGap);
        config.innerGap = std::clamp(config.innerGap, MinGap, MaxGap);
    }
    if (json.contains(OuterGap)) {
        config.outerGap = json[OuterGap].toInt(config.outerGap);
        config.outerGap = std::clamp(config.outerGap, MinGap, MaxGap);
    }
    if (json.contains(AutotileJsonKeys::UsePerSideOuterGap)) {
        config.usePerSideOuterGap = json[AutotileJsonKeys::UsePerSideOuterGap].toBool(config.usePerSideOuterGap);
    }
    if (json.contains(AutotileJsonKeys::OuterGapTop)) {
        config.outerGapTop = std::clamp(json[AutotileJsonKeys::OuterGapTop].toInt(config.outerGapTop), MinGap, MaxGap);
    }
    if (json.contains(AutotileJsonKeys::OuterGapBottom)) {
        config.outerGapBottom =
            std::clamp(json[AutotileJsonKeys::OuterGapBottom].toInt(config.outerGapBottom), MinGap, MaxGap);
    }
    if (json.contains(AutotileJsonKeys::OuterGapLeft)) {
        config.outerGapLeft =
            std::clamp(json[AutotileJsonKeys::OuterGapLeft].toInt(config.outerGapLeft), MinGap, MaxGap);
    }
    if (json.contains(AutotileJsonKeys::OuterGapRight)) {
        config.outerGapRight =
            std::clamp(json[AutotileJsonKeys::OuterGapRight].toInt(config.outerGapRight), MinGap, MaxGap);
    }
    if (json.contains(AutotileJsonKeys::InsertPosition)) {
        config.insertPosition = stringToInsertPosition(json[AutotileJsonKeys::InsertPosition].toString());
    }
    if (json.contains(FocusFollowsMouse)) {
        config.focusFollowsMouse = json[FocusFollowsMouse].toBool(config.focusFollowsMouse);
    }
    if (json.contains(FocusNewWindows)) {
        config.focusNewWindows = json[FocusNewWindows].toBool(config.focusNewWindows);
    }
    if (json.contains(SmartGaps)) {
        config.smartGaps = json[SmartGaps].toBool(config.smartGaps);
    }
    if (json.contains(AutotileJsonKeys::SingleWindowAspect)) {
        config.singleWindowAspect = static_cast<AutotileSingleWindowAspect>(
            std::clamp(json[AutotileJsonKeys::SingleWindowAspect].toInt(static_cast<int>(config.singleWindowAspect)),
                       MinSingleWindowAspect, MaxSingleWindowAspect));
    }
    if (json.contains(RespectMinimumSize)) {
        config.respectMinimumSize = json[RespectMinimumSize].toBool(config.respectMinimumSize);
    }
    if (json.contains(MaxWindows)) {
        config.maxWindows = json[MaxWindows].toInt(config.maxWindows);
        config.maxWindows = std::clamp(config.maxWindows, MinMaxWindows, MaxMaxWindows);
    }
    if (json.contains(OverflowBehavior)) {
        config.overflowBehavior = stringToOverflowBehavior(json[OverflowBehavior].toString());
    }
    return config;
}

AutotileConfig AutotileConfig::defaults()
{
    return AutotileConfig();
}

} // namespace PhosphorEngine
