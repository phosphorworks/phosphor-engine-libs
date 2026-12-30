// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "tilinggeneralcontroller.h"

#include "tilingmodulelogging.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigKeys.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>
#include <PhosphorPlacementControlCore/PlacementIpcClient.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/AutotileConstants.h>
#include <PhosphorTiles/ScriptedAlgorithmLoader.h>
#include <PhosphorTiles/SingleWindowAspect.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorTiles/TilingParams.h>
#include <PhosphorTiles/TilingState.h>
#include <PhosphorZones/AssignmentEntry.h>

#include <QGuiApplication>
#include <QJsonArray>
#include <QMetaType>
#include <QQmlPropertyMap>
#include <QRect>
#include <QScreen>
#include <QSet>

#include <algorithm>
#include <array>
#include <cmath>

namespace PhosphorPlacementTiling {

namespace {

using CD = PhosphorEngineRuntime::ConfigDefaults;

namespace ParamDefKeys {
constexpr QLatin1String Name{"name"};
constexpr QLatin1String Label{"label"};
constexpr QLatin1String Description{"description"};
constexpr QLatin1String Type{"type"};
constexpr QLatin1String DefaultValue{"defaultValue"};
constexpr QLatin1String MinValue{"minValue"};
constexpr QLatin1String MaxValue{"maxValue"};
constexpr QLatin1String EnumOptions{"enumOptions"};
} // namespace ParamDefKeys

namespace ParamTypes {
constexpr QLatin1String Number{"number"};
constexpr QLatin1String Double{"double"};
constexpr QLatin1String Int{"int"};
constexpr QLatin1String Bool{"bool"};
constexpr QLatin1String Enum{"enum"};
constexpr QLatin1String String{"string"};
} // namespace ParamTypes

bool isResetExemptAnchor(const QString& anchor)
{
    return anchor == QLatin1String("tilingEnabled") || anchor == QLatin1String("defaultAlgorithm")
        || anchor == QLatin1String("perAlgorithmSettings");
}

QString overrideKeyForAnchor(const QString& anchor)
{
    if (anchor == QLatin1String("splitRatio")) {
        return QStringLiteral("SplitRatio");
    }
    if (anchor == QLatin1String("masterCount")) {
        return QStringLiteral("MasterCount");
    }
    if (anchor == QLatin1String("maxWindows")) {
        return QStringLiteral("MaxWindows");
    }
    if (anchor == QLatin1String("singleWindowAspect")) {
        return QStringLiteral("SingleWindowAspect");
    }
    return QString();
}

bool isGapOrSmartGapKey(const QString& key)
{
    return key == QLatin1String("SmartGaps") || key == QLatin1String("InnerGap") || key == QLatin1String("OuterGap")
        || key == QLatin1String("UsePerSideOuterGap") || key == QLatin1String("OuterGapTop")
        || key == QLatin1String("OuterGapBottom") || key == QLatin1String("OuterGapLeft")
        || key == QLatin1String("OuterGapRight");
}

bool variantsEqual(const QVariant& a, const QVariant& b)
{
    if ((a.typeId() == QMetaType::Double || b.typeId() == QMetaType::Double) && a.typeId() != QMetaType::Bool
        && b.typeId() != QMetaType::Bool) {
        bool okA = false;
        bool okB = false;
        const double da = a.toDouble(&okA);
        const double db = b.toDouble(&okB);
        if (okA && okB) {
            return qFuzzyCompare(1.0 + da, 1.0 + db);
        }
    }
    return a == b;
}

QString humanizeParamName(const QString& name)
{
    if (name.isEmpty()) {
        return name;
    }
    QString out;
    out.reserve(name.size() + 4);
    for (qsizetype i = 0; i < name.size(); ++i) {
        const QChar ch = name.at(i);
        if (i == 0) {
            out.append(ch.toUpper());
        } else if (ch == QLatin1Char('_') || ch == QLatin1Char('-')) {
            out.append(QLatin1Char(' '));
        } else if (ch.isUpper() && !name.at(i - 1).isUpper()) {
            out.append(QLatin1Char(' '));
            out.append(ch.toLower());
        } else {
            out.append(ch);
        }
    }
    return out;
}

QVariant algorithmFieldDefault(const PhosphorTiles::TilingAlgorithm* algo, QLatin1String key)
{
    if (key == PhosphorTiles::AutotileJsonKeys::MaxWindows) {
        return algo != nullptr
            ? std::clamp(algo->defaultMaxWindows(), CD::autotileMaxWindowsMin(), CD::autotileMaxWindowsMax())
            : PhosphorTiles::AutotileDefaults::DefaultMaxWindows;
    }
    if (key == PhosphorTiles::AutotileJsonKeys::MasterCount) {
        return PhosphorTiles::AutotileDefaults::DefaultMasterCount;
    }
    return algo != nullptr
        ? std::clamp(algo->defaultSplitRatio(), CD::autotileSplitRatioMin(), CD::autotileSplitRatioMax())
        : PhosphorTiles::AutotileDefaults::DefaultSplitRatio;
}

bool fieldMatchesAlgorithmDefault(const PhosphorTiles::TilingAlgorithm* algo, QLatin1String key, const QVariant& value)
{
    if (key == PhosphorTiles::AutotileJsonKeys::SplitRatio) {
        return variantsEqual(value, algorithmFieldDefault(algo, key));
    }
    if (key == PhosphorTiles::AutotileJsonKeys::MaxWindows || key == PhosphorTiles::AutotileJsonKeys::MasterCount) {
        return value.toInt() == algorithmFieldDefault(algo, key).toInt();
    }
    return false;
}

QVariant clampNumericParam(const QVariantMap& defMap, double num, bool asInt)
{
    double clamped = num;
    if (defMap.contains(ParamDefKeys::MinValue) && defMap.contains(ParamDefKeys::MaxValue)) {
        const double minVal = defMap.value(ParamDefKeys::MinValue).toDouble();
        const double maxVal = defMap.value(ParamDefKeys::MaxValue).toDouble();
        if (minVal <= maxVal) {
            clamped = std::clamp(num, minVal, maxVal);
        }
    }
    return asInt ? QVariant(qRound(clamped)) : QVariant(clamped);
}

QVariantList fallbackMainAndStackPreview(int windowCount, double splitRatio, int masterCount, int singleWindowAspect)
{
    const int count = std::max(1, windowCount);
    QVariantList out;
    out.reserve(count);
    if (count == 1) {
        const QRect ref(0, 0, 1600, 900);
        const QRect fit = PhosphorTiles::fitSingleWindow(
            ref,
            static_cast<PhosphorTiles::AutotileSingleWindowAspect>(std::clamp(
                singleWindowAspect, PhosphorTiles::MinSingleWindowAspect, PhosphorTiles::MaxSingleWindowAspect)));
        out.append(QVariantMap{
            {QStringLiteral("x"), static_cast<double>(fit.x()) / ref.width()},
            {QStringLiteral("y"), static_cast<double>(fit.y()) / ref.height()},
            {QStringLiteral("w"), static_cast<double>(fit.width()) / ref.width()},
            {QStringLiteral("h"), static_cast<double>(fit.height()) / ref.height()},
            {QStringLiteral("focused"), true},
        });
        return out;
    }

    const int inMain = std::min(std::max(1, masterCount), count);
    const int others = count - inMain;
    const double width = others > 0 ? std::clamp(splitRatio, 0.1, 0.9) : 1.0;
    for (int i = 0; i < inMain; ++i) {
        out.append(QVariantMap{
            {QStringLiteral("x"), 0.0},
            {QStringLiteral("y"), static_cast<double>(i) / inMain},
            {QStringLiteral("w"), width},
            {QStringLiteral("h"), 1.0 / inMain},
            {QStringLiteral("focused"), i == 0},
        });
    }
    for (int i = 0; i < others; ++i) {
        out.append(QVariantMap{
            {QStringLiteral("x"), width},
            {QStringLiteral("y"), static_cast<double>(i) / others},
            {QStringLiteral("w"), 1.0 - width},
            {QStringLiteral("h"), 1.0 / others},
            {QStringLiteral("focused"), false},
        });
    }
    return out;
}

} // namespace

TilingGeneralController::TilingGeneralController(PhosphorControl::ConfigValueSource& source,
                                                 PhosphorEngineRuntime::Settings& settings,
                                                 PhosphorPlacementControlCore::PlacementControlSession& session,
                                                 PhosphorTiles::AlgorithmRegistry& algorithmRegistry,
                                                 PhosphorTiles::ScriptedAlgorithmLoader& scriptLoader, QObject* parent)
    : PhosphorControl::ConfigPageController(scopedTilingPageId(QStringLiteral("tiling-general")), source, pageEntries(),
                                            parent)
    , m_settings(settings)
    , m_session(session)
    , m_ipc(session.ipcClient())
    , m_algorithmRegistry(algorithmRegistry)
    , m_scriptLoader(scriptLoader)
{
    connect(this, &PhosphorControl::ConfigPageController::changed, this, [this] {
        rebuildActiveAlgorithmState();
        bumpRevision();
    });
    connect(&source, &PhosphorControl::ConfigValueSource::baselineChanged, this, [this] {
        refreshDirty();
        rebuildActiveAlgorithmState();
        bumpRevision();
    });
    connect(&m_settings, &PhosphorEngineRuntime::Settings::perScreenAutotileSettingsChanged, this, [this] {
        refreshDirty();
        rebuildActiveAlgorithmState();
        bumpRevision();
    });
    connect(&m_settings, &PhosphorEngineRuntime::Settings::defaultAutotileAlgorithmChanged, this, [this] {
        rebuildActiveAlgorithmState();
        bumpRevision();
    });
    connect(&m_settings, &PhosphorEngineRuntime::Settings::autotilePerAlgorithmSettingsChanged, this, [this] {
        rebuildPreview();
        bumpRevision();
    });
    connect(&m_scriptLoader, &PhosphorTiles::ScriptedAlgorithmLoader::algorithmsChanged, this, [this] {
        rebuildActiveAlgorithmState();
        bumpRevision();
    });

    if (m_ipc) {
        connect(m_ipc, &PhosphorPlacementControlCore::PlacementIpcClient::ready, this,
                &TilingGeneralController::refreshScreens);
        connect(m_ipc, &PhosphorPlacementControlCore::PlacementIpcClient::connectedChanged, this,
                [this](bool connected) {
                    if (!connected) {
                        ++m_screensGen;
                    }
                });
        connect(m_ipc, &PhosphorPlacementControlCore::PlacementIpcClient::disconnected, this, [this](const QString&) {
            ++m_screensGen;
            refreshScreens();
        });
    }

    refreshScreens();
    rebuildActiveAlgorithmState();
    resyncDirty();
}

TilingGeneralController::~TilingGeneralController() = default;

const QList<PhosphorControl::ConfigEntry>& TilingGeneralController::pageEntries()
{
    static const QList<PhosphorControl::ConfigEntry> entries = [] {
        const QString algoGroup = CD::tilingAlgorithmGroup();
        const QString mainArea = QStringLiteral("mainArea");
        const QString allScreens = QStringLiteral("allScreens");
        return QList<PhosphorControl::ConfigEntry>{
            // Mode enable and default algorithm are owned here so staged Apply /
            // Discard cover them, while Reset skips both.
            {QStringLiteral("tilingEnabled"), CD::tilingGroup(), CD::enabledKey()},
            {QStringLiteral("defaultAlgorithm"), algoGroup, CD::defaultKey()},
            {QStringLiteral("perAlgorithmSettings"), algoGroup, CD::perAlgorithmSettingsKey()},
            // Main area
            {QStringLiteral("splitRatio"), algoGroup, CD::splitRatioKey(), mainArea},
            {QStringLiteral("masterCount"), algoGroup, CD::masterCountKey(), mainArea},
            {QStringLiteral("maxWindows"), algoGroup, CD::maxWindowsKey(), mainArea},
            {QStringLiteral("singleWindowAspect"), algoGroup, CD::singleWindowAspectKey(), mainArea},
            // All screens
            {QStringLiteral("splitRatioStep"), algoGroup, CD::splitRatioStepKey(), allScreens},
        };
    }();
    return entries;
}

void TilingGeneralController::setCurrentScreen(const QString& screenId)
{
    const QString canonical =
        screenId.isEmpty() ? QString() : PhosphorEngineRuntime::Settings::canonicalPerScreenKey(screenId);
    if (m_currentScreen == canonical) {
        return;
    }
    m_currentScreen = canonical;
    Q_EMIT currentScreenChanged();
    rebuildActiveAlgorithmState();
    bumpRevision();
}

bool TilingGeneralController::currentScreenModified() const
{
    if (m_currentScreen.isEmpty()) {
        return false;
    }
    return m_settings.hasPerScreenAutotileAlgorithmSettings(
        PhosphorEngineRuntime::Settings::canonicalPerScreenKey(m_currentScreen));
}

bool TilingGeneralController::isModifiedFromDefault(const QString& anchor) const
{
    const QVariantMap info = meta(anchor);
    if (info.isEmpty() || !info.contains(QStringLiteral("defaultValue"))) {
        return false;
    }
    const QVariant current = values()->value(anchor);
    const QVariant def = info.value(QStringLiteral("defaultValue"));
    return !variantsEqual(current, def);
}

QVariant TilingGeneralController::effectiveValue(const QString& anchor) const
{
    const QString overrideKey = overrideKeyForAnchor(anchor);
    if (!m_currentScreen.isEmpty() && !overrideKey.isEmpty()) {
        const QString canonical = PhosphorEngineRuntime::Settings::canonicalPerScreenKey(m_currentScreen);
        const QVariantMap overrides = m_settings.getPerScreenAutotileSettings(canonical);
        if (overrides.contains(overrideKey)) {
            return overrides.value(overrideKey);
        }
    }
    return values()->value(anchor);
}

void TilingGeneralController::setScopedValue(const QString& anchor, const QVariant& value)
{
    const QString overrideKey = overrideKeyForAnchor(anchor);
    if (!m_currentScreen.isEmpty() && !overrideKey.isEmpty()) {
        const QString canonical = PhosphorEngineRuntime::Settings::canonicalPerScreenKey(m_currentScreen);
        m_settings.setPerScreenAutotileSetting(canonical, overrideKey, value);
        return;
    }
    values()->setProperty(anchor.toUtf8().constData(), value);
}

bool TilingGeneralController::isRowModified(const QString& anchor) const
{
    const QString overrideKey = overrideKeyForAnchor(anchor);
    if (!m_currentScreen.isEmpty() && !overrideKey.isEmpty()) {
        const QString canonical = PhosphorEngineRuntime::Settings::canonicalPerScreenKey(m_currentScreen);
        return m_settings.getPerScreenAutotileSettings(canonical).contains(overrideKey);
    }
    return isModifiedFromDefault(anchor);
}

void TilingGeneralController::resetRow(const QString& anchor)
{
    const QString overrideKey = overrideKeyForAnchor(anchor);
    if (!m_currentScreen.isEmpty() && !overrideKey.isEmpty()) {
        const QString canonical = PhosphorEngineRuntime::Settings::canonicalPerScreenKey(m_currentScreen);
        QVariantMap overrides = currentAlgorithmOverrides(canonical);
        if (!overrides.contains(overrideKey)) {
            return;
        }
        overrides.remove(overrideKey);
        m_settings.clearPerScreenAutotileAlgorithmSettings(canonical);
        for (auto it = overrides.constBegin(); it != overrides.constEnd(); ++it) {
            m_settings.setPerScreenAutotileSetting(canonical, it.key(), it.value());
        }
        return;
    }
    resetAnchors({anchor});
}

void TilingGeneralController::resetScreenOverrides(const QString& screenId)
{
    if (screenId.isEmpty()) {
        return;
    }
    const QString canonical = PhosphorEngineRuntime::Settings::canonicalPerScreenKey(screenId);
    m_settings.clearPerScreenAutotileAlgorithmSettings(canonical);
}

QVariant TilingGeneralController::customParamValue(const QString& paramName) const
{
    if (m_activeAlgorithmId.isEmpty() || paramName.isEmpty()) {
        return QVariant();
    }
    const auto defIt = std::find_if(m_customParams.cbegin(), m_customParams.cend(), [&paramName](const QVariant& v) {
        return v.toMap().value(ParamDefKeys::Name).toString() == paramName;
    });
    if (defIt == m_customParams.cend()) {
        return QVariant();
    }

    const QVariantMap entry = defIt->toMap();
    const QString type = entry.value(ParamDefKeys::Type).toString();
    const QVariant defVal = entry.value(ParamDefKeys::DefaultValue);
    QVariant val = defVal;

    const QVariantMap perAlgo = values()->value(QStringLiteral("perAlgorithmSettings")).toMap();
    const QVariantMap savedCustom =
        perAlgo.value(m_activeAlgorithmId).toMap().value(PhosphorTiles::AutotileJsonKeys::CustomParams).toMap();
    if (savedCustom.contains(paramName)) {
        const QVariant saved = savedCustom.value(paramName);
        if (type == ParamTypes::Number || type == ParamTypes::Double || type == ParamTypes::Int) {
            bool ok = false;
            const double num = saved.toDouble(&ok);
            if (ok && std::isfinite(num)) {
                val = clampNumericParam(entry, num, type == ParamTypes::Int);
            }
        } else if (type == ParamTypes::Enum) {
            const QString str = saved.toString();
            const QStringList opts = entry.value(ParamDefKeys::EnumOptions).toStringList();
            if (opts.contains(str)) {
                val = str;
            }
        } else if (type == ParamTypes::Bool) {
            val = saved.toBool();
        } else if (type == ParamTypes::String) {
            val = saved.toString();
        }
    }
    return val;
}

bool TilingGeneralController::isCustomParamModified(const QString& paramName) const
{
    if (m_activeAlgorithmId.isEmpty() || paramName.isEmpty()) {
        return false;
    }
    const auto defIt = std::find_if(m_customParams.cbegin(), m_customParams.cend(), [&paramName](const QVariant& v) {
        return v.toMap().value(ParamDefKeys::Name).toString() == paramName;
    });
    if (defIt == m_customParams.cend()) {
        return false;
    }
    const QVariant defVal = defIt->toMap().value(ParamDefKeys::DefaultValue);
    return !variantsEqual(customParamValue(paramName), defVal);
}

void TilingGeneralController::setCustomParam(const QString& paramName, const QVariant& value)
{
    if (m_activeAlgorithmId.isEmpty() || paramName.isEmpty()) {
        return;
    }
    PhosphorTiles::TilingAlgorithm* algo = m_algorithmRegistry.algorithm(m_activeAlgorithmId);
    if (algo == nullptr || !algo->supportsCustomParams()) {
        return;
    }
    const QVariantList defs = algo->customParamDefList();
    const auto defIt = std::find_if(defs.cbegin(), defs.cend(), [&paramName](const QVariant& v) {
        return v.toMap().value(ParamDefKeys::Name).toString() == paramName;
    });
    if (defIt == defs.cend()) {
        qCWarning(lcTilingModule) << "setCustomParam: unknown param" << paramName << "for" << m_activeAlgorithmId;
        return;
    }

    const QVariantMap defMap = defIt->toMap();
    const QString defType = defMap.value(ParamDefKeys::Type).toString();
    QVariant coerced;

    if (defType == ParamTypes::Number || defType == ParamTypes::Double || defType == ParamTypes::Int) {
        bool ok = false;
        const double num = value.toDouble(&ok);
        if (!ok || !std::isfinite(num)) {
            qCWarning(lcTilingModule) << "setCustomParam: rejecting invalid numeric value for" << paramName;
            return;
        }
        coerced = clampNumericParam(defMap, num, defType == ParamTypes::Int);
    } else if (defType == ParamTypes::Bool) {
        coerced = value.toBool();
    } else if (defType == ParamTypes::Enum) {
        const QString str = value.toString();
        const QStringList options = defMap.value(ParamDefKeys::EnumOptions).toStringList();
        if (!options.contains(str)) {
            qCWarning(lcTilingModule) << "setCustomParam: value" << str << "not in enum options for" << paramName;
            return;
        }
        coerced = str;
    } else if (defType == ParamTypes::String) {
        coerced = value.toString();
    } else {
        qCWarning(lcTilingModule) << "setCustomParam: unsupported param type" << defType << "for" << paramName;
        return;
    }

    if (variantsEqual(coerced, defMap.value(ParamDefKeys::DefaultValue))) {
        resetCustomParam(paramName);
        return;
    }

    QVariantMap perAlgo = values()->value(QStringLiteral("perAlgorithmSettings")).toMap();
    QVariantMap algoEntry = perAlgo.value(m_activeAlgorithmId).toMap();
    QVariantMap custom = algoEntry.value(PhosphorTiles::AutotileJsonKeys::CustomParams).toMap();

    if (custom.contains(paramName) && variantsEqual(custom.value(paramName), coerced)) {
        return;
    }

    custom.insert(paramName, coerced);
    algoEntry.insert(PhosphorTiles::AutotileJsonKeys::CustomParams, custom);

    constexpr std::array numericFields{PhosphorTiles::AutotileJsonKeys::SplitRatio,
                                       PhosphorTiles::AutotileJsonKeys::MasterCount,
                                       PhosphorTiles::AutotileJsonKeys::MaxWindows};
    for (const QLatin1String field : numericFields) {
        if (!algoEntry.contains(field)) {
            algoEntry.insert(field, algorithmFieldDefault(algo, field));
        }
    }

    perAlgo.insert(m_activeAlgorithmId, algoEntry);
    values()->setProperty("perAlgorithmSettings", perAlgo);
}

void TilingGeneralController::resetCustomParam(const QString& paramName)
{
    if (m_activeAlgorithmId.isEmpty() || paramName.isEmpty()) {
        return;
    }
    PhosphorTiles::TilingAlgorithm* algo = m_algorithmRegistry.algorithm(m_activeAlgorithmId);
    if (algo == nullptr || !algo->supportsCustomParams()) {
        return;
    }

    QVariantMap perAlgo = values()->value(QStringLiteral("perAlgorithmSettings")).toMap();
    if (!perAlgo.contains(m_activeAlgorithmId)) {
        return;
    }
    QVariantMap algoEntry = perAlgo.value(m_activeAlgorithmId).toMap();
    QVariantMap custom = algoEntry.value(PhosphorTiles::AutotileJsonKeys::CustomParams).toMap();
    if (!custom.contains(paramName)) {
        return;
    }
    custom.remove(paramName);
    if (custom.isEmpty()) {
        algoEntry.remove(PhosphorTiles::AutotileJsonKeys::CustomParams);
    } else {
        algoEntry.insert(PhosphorTiles::AutotileJsonKeys::CustomParams, custom);
    }

    constexpr std::array numericFields{PhosphorTiles::AutotileJsonKeys::SplitRatio,
                                       PhosphorTiles::AutotileJsonKeys::MasterCount,
                                       PhosphorTiles::AutotileJsonKeys::MaxWindows};
    bool allDefault = custom.isEmpty();
    for (const QLatin1String field : numericFields) {
        if (algoEntry.contains(field)) {
            allDefault = allDefault && fieldMatchesAlgorithmDefault(algo, field, algoEntry.value(field));
        }
    }

    if (allDefault) {
        perAlgo.remove(m_activeAlgorithmId);
    } else {
        perAlgo.insert(m_activeAlgorithmId, algoEntry);
    }
    values()->setProperty("perAlgorithmSettings", perAlgo);
}

bool TilingGeneralController::isDirty() const
{
    return PhosphorControl::ConfigPageController::isDirty() || m_settings.hasUnsavedPerScreenAutotileAlgorithmEdits();
}

void TilingGeneralController::discard()
{
    m_settings.discardPerScreenAutotileAlgorithmEdits();
    PhosphorControl::ConfigPageController::discard();
    refreshDirty();
    rebuildActiveAlgorithmState();
    bumpRevision();
}

void TilingGeneralController::resetToDefaults()
{
    QStringList resettable;
    for (const PhosphorControl::ConfigEntry& entry : pageEntries()) {
        if (!isResetExemptAnchor(entry.anchor)) {
            resettable.append(entry.anchor);
        }
    }
    resetAnchors(resettable);

    // Clear custom parameters for the active algorithm while preserving
    // unrelated algorithms' saved tuning.
    if (!m_activeAlgorithmId.isEmpty()) {
        QVariantMap perAlgo = values()->value(QStringLiteral("perAlgorithmSettings")).toMap();
        if (perAlgo.contains(m_activeAlgorithmId)) {
            QVariantMap algoEntry = perAlgo.value(m_activeAlgorithmId).toMap();
            if (algoEntry.contains(PhosphorTiles::AutotileJsonKeys::CustomParams)) {
                algoEntry.remove(PhosphorTiles::AutotileJsonKeys::CustomParams);
                const PhosphorTiles::TilingAlgorithm* algo = m_algorithmRegistry.algorithm(m_activeAlgorithmId);
                constexpr std::array numericFields{PhosphorTiles::AutotileJsonKeys::SplitRatio,
                                                   PhosphorTiles::AutotileJsonKeys::MasterCount,
                                                   PhosphorTiles::AutotileJsonKeys::MaxWindows};
                bool allDefault = true;
                for (const QLatin1String field : numericFields) {
                    if (algoEntry.contains(field)) {
                        allDefault = allDefault && fieldMatchesAlgorithmDefault(algo, field, algoEntry.value(field));
                    }
                }
                if (allDefault) {
                    perAlgo.remove(m_activeAlgorithmId);
                } else {
                    perAlgo.insert(m_activeAlgorithmId, algoEntry);
                }
                values()->setProperty("perAlgorithmSettings", perAlgo);
            }
        }
    }

    // Clear algorithm-subset per-screen overrides across all screens.
    m_settings.clearAllPerScreenAutotileAlgorithmSettings();
}

void TilingGeneralController::refreshScreens()
{
    const quint64 gen = ++m_screensGen;

    QVariantList detected;
    QSet<QString> seen;
    if (qobject_cast<QGuiApplication*>(QCoreApplication::instance()) != nullptr) {
        for (const QScreen* screen : QGuiApplication::screens()) {
            if (screen == nullptr) {
                continue;
            }
            QString screenId = PhosphorScreens::ScreenIdentity::identifierFor(screen);
            if (screenId.isEmpty()) {
                screenId = screen->name();
            }
            if (!screenId.isEmpty()) {
                screenId = PhosphorEngineRuntime::Settings::canonicalPerScreenKey(screenId);
            }
            if (!screenId.isEmpty() && !seen.contains(screenId)) {
                seen.insert(screenId);
                detected.append(QVariantMap{
                    {QStringLiteral("id"), screenId},
                    {QStringLiteral("label"), screen->name().isEmpty() ? screenId : screen->name()},
                });
            }
        }
    }

    auto applyScreens = [this](const QVariantList& list) {
        if (m_screens == list) {
            return;
        }
        m_screens = list;
        Q_EMIT screensChanged();
    };

    if (!m_ipc || !m_ipc->isConnected()) {
        applyScreens(detected);
        return;
    }

    m_ipc->call(PhosphorPlacementIpc::Target::Screens, QLatin1StringView("list"), {}, this,
                [this, gen, detected, applyScreens](const PhosphorIpc::IpcReply& reply) {
                    if (gen != m_screensGen) {
                        return;
                    }
                    if (reply.isError() || !reply.result.isArray()) {
                        applyScreens(detected);
                        return;
                    }
                    const QList<PhosphorPlacementIpc::ScreenInfo> monitors =
                        PhosphorPlacementIpc::listFromJson<PhosphorPlacementIpc::ScreenInfo>(reply.result.toArray());
                    QVariantList ipcScreens;
                    QSet<QString> seenIds;
                    for (const PhosphorPlacementIpc::ScreenInfo& monitor : monitors) {
                        if (!monitor.parts.isEmpty()) {
                            for (const PhosphorPlacementIpc::ScreenPart& part : monitor.parts) {
                                const QString canonical = part.screen.isEmpty()
                                    ? QString()
                                    : PhosphorEngineRuntime::Settings::canonicalPerScreenKey(part.screen);
                                if (!canonical.isEmpty() && !seenIds.contains(canonical)) {
                                    seenIds.insert(canonical);
                                    ipcScreens.append(QVariantMap{
                                        {QStringLiteral("id"), canonical},
                                        {QStringLiteral("label"), !part.name.isEmpty() ? part.name : canonical},
                                    });
                                }
                            }
                            continue;
                        }
                        const QString canonical = monitor.screen.isEmpty()
                            ? QString()
                            : PhosphorEngineRuntime::Settings::canonicalPerScreenKey(monitor.screen);
                        if (!canonical.isEmpty() && !seenIds.contains(canonical)) {
                            seenIds.insert(canonical);
                            const QString label = !monitor.name.isEmpty()
                                ? monitor.name
                                : (!monitor.output.isEmpty() ? monitor.output : canonical);
                            ipcScreens.append(QVariantMap{
                                {QStringLiteral("id"), canonical},
                                {QStringLiteral("label"), label},
                            });
                        }
                    }
                    applyScreens(ipcScreens.isEmpty() ? detected : ipcScreens);
                });
}

QVariantMap TilingGeneralController::currentAlgorithmOverrides(const QString& screenId) const
{
    QVariantMap filtered;
    const QString canonical = PhosphorEngineRuntime::Settings::canonicalPerScreenKey(screenId);
    const QVariantMap all = m_settings.getPerScreenAutotileSettings(canonical);
    for (auto it = all.constBegin(); it != all.constEnd(); ++it) {
        if (!isGapOrSmartGapKey(it.key())) {
            filtered.insert(it.key(), it.value());
        }
    }
    return filtered;
}

void TilingGeneralController::rebuildActiveAlgorithmState()
{
    QString effectiveId = m_settings.defaultAutotileAlgorithm();
    if (!m_currentScreen.isEmpty()) {
        const QString screenAlgo =
            m_settings.getPerScreenAutotileSettings(m_currentScreen).value(QStringLiteral("Algorithm")).toString();
        if (!screenAlgo.isEmpty()) {
            effectiveId = screenAlgo;
        }
    }
    if (effectiveId == PhosphorZones::NoTilingAlgorithm) {
        effectiveId.clear();
    }

    QString algoName;
    bool supportsRatio = true;
    bool supportsMaster = true;
    bool supportsSingle = false;
    if (!effectiveId.isEmpty()) {
        if (const PhosphorTiles::TilingAlgorithm* algo = m_algorithmRegistry.algorithm(effectiveId)) {
            algoName = algo->name();
            supportsRatio = algo->supportsSplitRatio();
            supportsMaster = algo->supportsMasterCount();
            supportsSingle = algo->supportsSingleWindow();
        } else {
            algoName = effectiveId;
        }
    }

    const bool changed = (m_activeAlgorithmId != effectiveId) || (m_activeAlgorithmName != algoName)
        || (m_activeSupportsSplitRatio != supportsRatio) || (m_activeSupportsMasterCount != supportsMaster)
        || (m_activeSupportsSingleWindow != supportsSingle);
    m_activeAlgorithmId = effectiveId;
    m_activeAlgorithmName = algoName;
    m_activeSupportsSplitRatio = supportsRatio;
    m_activeSupportsMasterCount = supportsMaster;
    m_activeSupportsSingleWindow = supportsSingle;
    if (changed) {
        Q_EMIT activeAlgorithmChanged();
    }

    rebuildCustomParams();
    rebuildPreview();
}

void TilingGeneralController::rebuildCustomParams()
{
    QVariantList rows;
    const PhosphorTiles::TilingAlgorithm* algo =
        m_activeAlgorithmId.isEmpty() ? nullptr : m_algorithmRegistry.algorithm(m_activeAlgorithmId);
    if (algo != nullptr && algo->supportsCustomParams()) {
        const QVariantList defs = algo->customParamDefList();
        rows.reserve(defs.size());
        for (const QVariant& defVar : defs) {
            QVariantMap entry = defVar.toMap();
            const QString name = entry.value(ParamDefKeys::Name).toString();
            const QString desc = entry.value(ParamDefKeys::Description).toString().trimmed();
            entry.insert(ParamDefKeys::Label, desc.isEmpty() ? humanizeParamName(name) : desc);
            rows.append(entry);
        }
    }

    if (m_customParams == rows) {
        return;
    }
    m_customParams = std::move(rows);
    Q_EMIT customParamsChanged();
}

void TilingGeneralController::rebuildPreview()
{
    const double ratio = effectiveValue(QStringLiteral("splitRatio")).toDouble();
    const int masterCount = std::max(1, effectiveValue(QStringLiteral("masterCount")).toInt());
    const int maxWindows = std::max(1, effectiveValue(QStringLiteral("maxWindows")).toInt());
    const int singleAspect = effectiveValue(QStringLiteral("singleWindowAspect")).toInt();

    QVariantList windows;
    PhosphorTiles::TilingAlgorithm* algo =
        m_activeAlgorithmId.isEmpty() ? nullptr : m_algorithmRegistry.algorithm(m_activeAlgorithmId);
    if (algo == nullptr) {
        windows = fallbackMainAndStackPreview(maxWindows, ratio, masterCount, singleAspect);
    } else if (maxWindows == 1 && !algo->supportsSingleWindow()) {
        windows = fallbackMainAndStackPreview(1, ratio, masterCount, singleAspect);
    } else {
        const int previewW = 1600;
        const int previewH = 900;
        const QRect previewRect(0, 0, previewW, previewH);
        PhosphorTiles::TilingState state(QStringLiteral("preview"));
        state.setMasterCount(masterCount);
        state.setSplitRatio(std::clamp(ratio, CD::autotileSplitRatioMin(), CD::autotileSplitRatioMax()));

        PhosphorTiles::TilingParams params = PhosphorTiles::TilingParams::forPreview(maxWindows, previewRect, &state);
        QVariantMap customMap;
        for (const QVariant& item : m_customParams) {
            const QString name = item.toMap().value(ParamDefKeys::Name).toString();
            if (!name.isEmpty()) {
                customMap.insert(name, customParamValue(name));
            }
        }
        params.customParams = customMap;

        const QVector<QRect> zones = algo->calculateZones(params);
        windows.reserve(zones.size());
        for (int i = 0; i < zones.size(); ++i) {
            const QRect& z = zones.at(i);
            windows.append(QVariantMap{
                {QStringLiteral("x"), std::clamp(static_cast<double>(z.x()) / previewW, 0.0, 1.0)},
                {QStringLiteral("y"), std::clamp(static_cast<double>(z.y()) / previewH, 0.0, 1.0)},
                {QStringLiteral("w"), std::clamp(static_cast<double>(z.width()) / previewW, 0.0, 1.0)},
                {QStringLiteral("h"), std::clamp(static_cast<double>(z.height()) / previewH, 0.0, 1.0)},
                {QStringLiteral("focused"), i == 0},
            });
        }
    }

    if (m_previewWindows == windows) {
        return;
    }
    m_previewWindows = std::move(windows);
    Q_EMIT previewChanged();
}

void TilingGeneralController::bumpRevision()
{
    ++m_revision;
    Q_EMIT revisionChanged();
}

} // namespace PhosphorPlacementTiling
