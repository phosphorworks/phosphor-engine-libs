// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "scrollingcolumnscontroller.h"

#include "scrollingmodulelogging.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsInterfaces.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>
#include <PhosphorPlacementControlCore/PlacementIpcClient.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>
#include <PhosphorScreens/ScreenIdentity.h>

#include <QCoreApplication>
#include <QGuiApplication>
#include <QJsonArray>
#include <QQmlPropertyMap>
#include <QScreen>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace PhosphorPlacementScrolling {

namespace {

using CD = PhosphorEngineRuntime::ConfigDefaults;

const QStringList& perScreenSizingKeys()
{
    static const QStringList keys{
        QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::DefaultColumnWidthKind),
        QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::DefaultColumnWidthValue),
        QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::DefaultColumnWidthPresetIndex),
        QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::DefaultColumnDisplay),
        QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::DefaultWindowHeightKind),
        QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::DefaultWindowHeightValue),
        QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::DefaultWindowHeightPresetIndex),
    };
    return keys;
}

bool isPresetAnchor(const QString& anchor)
{
    return anchor == QLatin1String("presetColumnWidths") || anchor == QLatin1String("presetWindowHeights");
}

QStringList splitPresetEntries(const QString& raw)
{
    if (raw.trimmed().isEmpty()) {
        return {};
    }
    return raw.split(QLatin1Char(','), Qt::SkipEmptyParts);
}

int fractionToPercent(const QString& token)
{
    bool ok = false;
    const double val = token.trimmed().toDouble(&ok);
    if (!ok || !std::isfinite(val)) {
        return 0;
    }
    return static_cast<int>(std::lround(std::clamp(val, 0.0, 1.0) * 100.0));
}

} // namespace

ScrollingColumnsController::ScrollingColumnsController(PhosphorControl::ConfigValueSource& source,
                                                       PhosphorEngineRuntime::Settings& settings,
                                                       PhosphorPlacementControlCore::PlacementControlSession& session,
                                                       QObject* parent)
    : PhosphorControl::ConfigPageController(scopedScrollingPageId(QStringLiteral("scrolling-columns")), source,
                                            pageEntries(), parent)
    , m_settings(settings)
    , m_ipc(session.ipcClient())
{
    connect(this, &PhosphorControl::ConfigPageController::changed, this, [this] {
        clampPresetIndices();
        bumpRevision();
    });
    connect(&source, &PhosphorControl::ConfigValueSource::baselineChanged, this, [this] {
        refreshDirty();
        bumpRevision();
    });
    connect(&m_settings, &PhosphorEngineRuntime::Settings::perScreenScrollingSettingsChanged, this, [this] {
        refreshDirty();
        bumpRevision();
    });

    if (m_ipc) {
        connect(m_ipc, &PhosphorPlacementControlCore::PlacementIpcClient::ready, this,
                &ScrollingColumnsController::refreshScreens);
        connect(m_ipc, &PhosphorPlacementControlCore::PlacementIpcClient::connectedChanged, this,
                [this](bool connected) {
                    if (!connected) {
                        ++m_screensGen;
                        refreshScreens();
                    }
                });
    }

    refreshScreens();
    resyncDirty();
}

ScrollingColumnsController::~ScrollingColumnsController() = default;

const QList<PhosphorControl::ConfigEntry>& ScrollingColumnsController::pageEntries()
{
    static const QList<PhosphorControl::ConfigEntry> entries = [] {
        const QString newColumns = QStringLiteral("newColumns");
        const QString presets = QStringLiteral("scrollingPresets");
        const QString resizeSteps = QStringLiteral("resizeSteps");
        return QList<PhosphorControl::ConfigEntry>{
            // New columns
            {QStringLiteral("defaultColumnWidthKind"), CD::scrollingGroup(), CD::defaultColumnWidthKindKey(),
             newColumns},
            {QStringLiteral("defaultColumnWidthValue"), CD::scrollingGroup(), CD::defaultColumnWidthValueKey(),
             newColumns},
            {QStringLiteral("defaultColumnWidthPresetIndex"), CD::scrollingGroup(),
             CD::defaultColumnWidthPresetIndexKey(), newColumns},
            {QStringLiteral("defaultColumnDisplay"), CD::scrollingGroup(), CD::defaultColumnDisplayKey(), newColumns},
            {QStringLiteral("defaultWindowHeightKind"), CD::scrollingGroup(), CD::defaultWindowHeightKindKey(),
             newColumns},
            {QStringLiteral("defaultWindowHeightValue"), CD::scrollingGroup(), CD::defaultWindowHeightValueKey(),
             newColumns},
            {QStringLiteral("defaultWindowHeightPresetIndex"), CD::scrollingGroup(),
             CD::defaultWindowHeightPresetIndexKey(), newColumns},
            // Presets
            {QStringLiteral("presetColumnWidths"), CD::scrollingGroup(), CD::presetColumnWidthsKey(), presets},
            {QStringLiteral("presetWindowHeights"), CD::scrollingGroup(), CD::presetWindowHeightsKey(), presets},
            // Resize steps
            {QStringLiteral("columnWidthStep"), CD::scrollingBehaviorGroup(), CD::columnWidthStepPercentKey(),
             resizeSteps},
            {QStringLiteral("windowHeightStep"), CD::scrollingBehaviorGroup(), CD::windowHeightStepPercentKey(),
             resizeSteps},
        };
    }();
    return entries;
}

QVariantMap ScrollingColumnsController::constants() const
{
    return {
        {QStringLiteral("widthKindProportion"), CD::scrollingWidthKindProportion()},
        {QStringLiteral("widthKindFixed"), CD::scrollingWidthKindFixed()},
        {QStringLiteral("widthKindClientDecides"), CD::scrollingWidthKindClientDecides()},
        {QStringLiteral("widthKindPreset"), CD::scrollingWidthKindPreset()},
        {QStringLiteral("proportionMinPercent"),
         static_cast<int>(std::lround(CD::scrollingDefaultColumnWidthProportionMin() * 100.0))},
        {QStringLiteral("proportionMaxPercent"),
         static_cast<int>(std::lround(CD::scrollingDefaultColumnWidthProportionMax() * 100.0))},
        {QStringLiteral("fixedWidthMin"), static_cast<int>(CD::scrollingDefaultColumnWidthFixedMin())},
        {QStringLiteral("fixedWidthMax"), static_cast<int>(CD::scrollingDefaultColumnWidthFixedMax())},
        {QStringLiteral("fixedWidthStep"), static_cast<int>(CD::scrollingDefaultColumnWidthFixedStep())},
        {QStringLiteral("heightKindAuto"), CD::scrollingHeightKindAuto()},
        {QStringLiteral("heightKindFixed"), CD::scrollingHeightKindFixed()},
        {QStringLiteral("heightKindPreset"), CD::scrollingHeightKindPreset()},
        {QStringLiteral("heightKindClientDecides"), CD::scrollingHeightKindClientDecides()},
        {QStringLiteral("fixedHeightMin"), static_cast<int>(CD::scrollingDefaultWindowHeightMin())},
        {QStringLiteral("fixedHeightMax"), static_cast<int>(CD::scrollingDefaultWindowHeightMax())},
        {QStringLiteral("fixedHeightStep"), static_cast<int>(CD::scrollingDefaultWindowHeightStep())},
        {QStringLiteral("presetMaxEntries"), CD::scrollingPresetIndexMax() + 1},
        {QStringLiteral("stepPercentMin"), CD::scrollingStepPercentMin()},
        {QStringLiteral("stepPercentMax"), CD::scrollingStepPercentMax()},
    };
}

QVariantList ScrollingColumnsController::screenItems() const
{
    QVariantList out;
    out.reserve(m_screens.size());
    for (const QString& id : m_screens) {
        const QString label = m_screenLabels.value(id);
        out.append(QVariantMap{
            {QStringLiteral("id"), id},
            {QStringLiteral("label"), label.isEmpty() ? id : label},
        });
    }
    return out;
}

void ScrollingColumnsController::setSelectedScreen(const QString& screenId)
{
    const QString canonical =
        screenId.isEmpty() ? QString() : PhosphorEngineRuntime::Settings::canonicalPerScreenKey(screenId);
    const QString normalized = (canonical.isEmpty() || !m_screens.contains(canonical)) ? QString() : canonical;
    if (m_selectedScreen == normalized) {
        return;
    }
    m_selectedScreen = normalized;
    Q_EMIT selectedScreenChanged();
    bumpRevision();
}

bool ScrollingColumnsController::currentScreenModified() const
{
    return !m_selectedScreen.isEmpty() && m_settings.hasPerScreenScrollingSizingSettings(m_selectedScreen);
}

QString ScrollingColumnsController::overrideKeyForAnchor(const QString& anchor)
{
    if (anchor == QLatin1String("defaultColumnWidthKind")) {
        return QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::DefaultColumnWidthKind);
    }
    if (anchor == QLatin1String("defaultColumnWidthValue")) {
        return QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::DefaultColumnWidthValue);
    }
    if (anchor == QLatin1String("defaultColumnWidthPresetIndex")) {
        return QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::DefaultColumnWidthPresetIndex);
    }
    if (anchor == QLatin1String("defaultColumnDisplay")) {
        return QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::DefaultColumnDisplay);
    }
    if (anchor == QLatin1String("defaultWindowHeightKind")) {
        return QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::DefaultWindowHeightKind);
    }
    if (anchor == QLatin1String("defaultWindowHeightValue")) {
        return QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::DefaultWindowHeightValue);
    }
    if (anchor == QLatin1String("defaultWindowHeightPresetIndex")) {
        return QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::DefaultWindowHeightPresetIndex);
    }
    return QString();
}

bool ScrollingColumnsController::isModifiedFromDefault(const QString& anchor) const
{
    const QString overrideKey = overrideKeyForAnchor(anchor);
    if (!m_selectedScreen.isEmpty() && !overrideKey.isEmpty()) {
        const QVariantMap map = m_settings.getPerScreenScrollingSettings(m_selectedScreen);
        return map.contains(overrideKey);
    }
    const QVariantMap info = meta(anchor);
    if (info.isEmpty() || !info.contains(QStringLiteral("defaultValue"))) {
        return false;
    }
    if (anchor == QLatin1String("defaultColumnWidthValue")) {
        const int kind = values()->value(QStringLiteral("defaultColumnWidthKind")).toInt();
        const double current = values()->value(anchor).toDouble();
        const double expected = (kind == CD::scrollingWidthKindFixed()) ? CD::scrollingDefaultColumnWidthFixedPx()
                                                                        : CD::scrollingDefaultColumnWidthValue();
        return !qFuzzyCompare(1.0 + current, 1.0 + expected);
    }
    return values()->value(anchor) != info.value(QStringLiteral("defaultValue"));
}

QVariant ScrollingColumnsController::effectiveValue(const QString& anchor) const
{
    const QString overrideKey = overrideKeyForAnchor(anchor);
    if (!m_selectedScreen.isEmpty() && !overrideKey.isEmpty()) {
        const QVariantMap map = m_settings.getPerScreenScrollingSettings(m_selectedScreen);
        if (map.contains(overrideKey)) {
            return map.value(overrideKey);
        }
    }
    return values()->value(anchor);
}

void ScrollingColumnsController::setEffectiveValue(const QString& anchor, const QVariant& value)
{
    const QString overrideKey = overrideKeyForAnchor(anchor);
    if (!m_selectedScreen.isEmpty() && !overrideKey.isEmpty()) {
        namespace K = PhosphorEngineRuntime::PerScreenScrollingKey;
        const QVariantMap current = m_settings.getPerScreenScrollingSettings(m_selectedScreen);
        if (anchor == QLatin1String("defaultColumnWidthValue")
            || anchor == QLatin1String("defaultColumnWidthPresetIndex")) {
            const QString kindKey = QString::fromLatin1(K::DefaultColumnWidthKind);
            if (!current.contains(kindKey)) {
                m_settings.setPerScreenScrollingSetting(
                    m_selectedScreen, kindKey, effectiveValue(QStringLiteral("defaultColumnWidthKind")).toInt());
            }
            m_settings.setPerScreenScrollingSetting(m_selectedScreen, overrideKey, value);
            return;
        }
        if (anchor == QLatin1String("defaultWindowHeightValue")
            || anchor == QLatin1String("defaultWindowHeightPresetIndex")) {
            const QString kindKey = QString::fromLatin1(K::DefaultWindowHeightKind);
            if (!current.contains(kindKey)) {
                m_settings.setPerScreenScrollingSetting(
                    m_selectedScreen, kindKey, effectiveValue(QStringLiteral("defaultWindowHeightKind")).toInt());
            }
            m_settings.setPerScreenScrollingSetting(m_selectedScreen, overrideKey, value);
            return;
        }
        if (anchor == QLatin1String("defaultColumnWidthKind")) {
            const int nextKind = value.toInt();
            const double currentEffectiveWidth = effectiveValue(QStringLiteral("defaultColumnWidthValue")).toDouble();
            m_settings.setPerScreenScrollingSetting(m_selectedScreen, overrideKey, value);
            const QString valueKey = QString::fromLatin1(K::DefaultColumnWidthValue);
            if (nextKind == CD::scrollingWidthKindFixed()
                && currentEffectiveWidth < CD::scrollingDefaultColumnWidthFixedMin()) {
                m_settings.setPerScreenScrollingSetting(m_selectedScreen, valueKey,
                                                        CD::scrollingDefaultColumnWidthFixedPx());
            } else if (nextKind == CD::scrollingWidthKindProportion()
                       && currentEffectiveWidth > CD::scrollingDefaultColumnWidthProportionMax()) {
                m_settings.setPerScreenScrollingSetting(m_selectedScreen, valueKey,
                                                        CD::scrollingDefaultColumnWidthValue());
            }
            return;
        }
        m_settings.setPerScreenScrollingSetting(m_selectedScreen, overrideKey, value);
        return;
    }
    values()->setProperty(anchor.toUtf8().constData(), value);
}

void ScrollingColumnsController::resetEffectiveAnchor(const QString& anchor)
{
    const QString overrideKey = overrideKeyForAnchor(anchor);
    if (!m_selectedScreen.isEmpty() && !overrideKey.isEmpty()) {
        namespace K = PhosphorEngineRuntime::PerScreenScrollingKey;
        QSet<QString> keysToRemove{overrideKey};
        if (anchor == QLatin1String("defaultColumnWidthKind")) {
            keysToRemove.insert(QString::fromLatin1(K::DefaultColumnWidthValue));
            keysToRemove.insert(QString::fromLatin1(K::DefaultColumnWidthPresetIndex));
        } else if (anchor == QLatin1String("defaultWindowHeightKind")) {
            keysToRemove.insert(QString::fromLatin1(K::DefaultWindowHeightValue));
            keysToRemove.insert(QString::fromLatin1(K::DefaultWindowHeightPresetIndex));
        }
        const QVariantMap map = m_settings.getPerScreenScrollingSettings(m_selectedScreen);
        QVariantMap remaining;
        for (const QString& key : perScreenSizingKeys()) {
            if (!keysToRemove.contains(key) && map.contains(key)) {
                remaining.insert(key, map.value(key));
            }
        }
        m_settings.clearPerScreenScrollingSizingSettings(m_selectedScreen);
        for (auto it = remaining.cbegin(); it != remaining.cend(); ++it) {
            m_settings.setPerScreenScrollingSetting(m_selectedScreen, it.key(), it.value());
        }
        return;
    }
    resetAnchors({anchor});
}

void ScrollingColumnsController::clearScreenSizingOverrides(const QString& screenId)
{
    if (screenId.isEmpty()) {
        return;
    }
    m_settings.clearPerScreenScrollingSizingSettings(PhosphorEngineRuntime::Settings::canonicalPerScreenKey(screenId));
}

QVariantList ScrollingColumnsController::presetPercents(const QString& anchor) const
{
    if (!isPresetAnchor(anchor)) {
        return {};
    }
    const QStringList tokens = splitPresetEntries(values()->value(anchor).toString());
    QVariantList out;
    out.reserve(tokens.size());
    for (const QString& token : tokens) {
        out.append(fractionToPercent(token));
    }
    return out;
}

void ScrollingColumnsController::addPresetPercent(const QString& anchor, int percent)
{
    if (!isPresetAnchor(anchor)) {
        return;
    }
    const int clamped = std::clamp(percent, 1, 100);
    QStringList tokens = splitPresetEntries(values()->value(anchor).toString());
    if (tokens.size() >= CD::scrollingPresetIndexMax() + 1) {
        return;
    }
    for (const QString& token : std::as_const(tokens)) {
        if (fractionToPercent(token) == clamped) {
            return;
        }
    }
    tokens.append(QString::number(static_cast<double>(clamped) / 100.0, 'f', 3));
    values()->setProperty(anchor.toUtf8().constData(), tokens.join(QLatin1Char(',')));
}

void ScrollingColumnsController::removePresetAt(const QString& anchor, int index)
{
    if (!isPresetAnchor(anchor)) {
        return;
    }
    QStringList tokens = splitPresetEntries(values()->value(anchor).toString());
    if (tokens.size() <= 1 || index < 0 || index >= tokens.size()) {
        return;
    }
    tokens.removeAt(index);
    values()->setProperty(anchor.toUtf8().constData(), tokens.join(QLatin1Char(',')));
}

bool ScrollingColumnsController::isDirty() const
{
    return PhosphorControl::ConfigPageController::isDirty() || m_settings.hasUnsavedPerScreenScrollingSizingEdits();
}

void ScrollingColumnsController::apply()
{
    if (!PhosphorControl::ConfigPageController::isDirty() && m_settings.hasUnsavedPerScreenScrollingSizingEdits()) {
        const bool ok = source().commit();
        if (ok) {
            refreshDirty();
            bumpRevision();
        }
        Q_EMIT applyResult(ok, ok ? QString() : scrollingTr("Could not save column settings."));
        return;
    }
    PhosphorControl::ConfigPageController::apply();
}

void ScrollingColumnsController::discard()
{
    m_settings.discardPerScreenScrollingSizingEdits();
    PhosphorControl::ConfigPageController::discard();
    refreshDirty();
    bumpRevision();
}

void ScrollingColumnsController::resetToDefaults()
{
    m_settings.clearAllPerScreenScrollingSizingSettings();
    PhosphorControl::ConfigPageController::resetToDefaults();
}

void ScrollingColumnsController::clampPresetIndices()
{
    const auto clampIndex = [this](const QString& listAnchor, const QString& indexAnchor) {
        const int count = splitPresetEntries(values()->value(listAnchor).toString()).size();
        const int maxIdx = std::max(0, std::min(count, CD::scrollingPresetIndexMax() + 1) - 1);
        if (values()->value(indexAnchor).toInt() > maxIdx) {
            values()->setProperty(indexAnchor.toUtf8().constData(), maxIdx);
        }
    };
    clampIndex(QStringLiteral("presetColumnWidths"), QStringLiteral("defaultColumnWidthPresetIndex"));
    clampIndex(QStringLiteral("presetWindowHeights"), QStringLiteral("defaultWindowHeightPresetIndex"));
}

void ScrollingColumnsController::bumpRevision()
{
    ++m_revision;
    Q_EMIT revisionChanged();
}

void ScrollingColumnsController::refreshScreens()
{
    const quint64 gen = ++m_screensGen;

    QStringList detectedScreens;
    QHash<QString, QString> detectedLabels;
    if (qobject_cast<QGuiApplication*>(QCoreApplication::instance()) != nullptr) {
        for (const QScreen* screen : QGuiApplication::screens()) {
            if (screen == nullptr) {
                continue;
            }
            QString screenId = PhosphorScreens::ScreenIdentity::identifierFor(screen);
            if (screenId.isEmpty()) {
                screenId = screen->name();
            }
            screenId = PhosphorEngineRuntime::Settings::canonicalPerScreenKey(screenId);
            if (!screenId.isEmpty() && !detectedScreens.contains(screenId)) {
                detectedScreens.append(screenId);
                detectedLabels.insert(screenId, screen->name().isEmpty() ? screenId : screen->name());
            }
        }
    }

    auto applyScreens = [this](const QStringList& screens, const QHash<QString, QString>& labels) {
        const bool changed = (m_screens != screens) || (m_screenLabels != labels);
        m_screens = screens;
        m_screenLabels = labels;
        if (!m_selectedScreen.isEmpty() && !m_screens.contains(m_selectedScreen)) {
            m_selectedScreen.clear();
            Q_EMIT selectedScreenChanged();
        }
        if (changed) {
            Q_EMIT screensChanged();
            bumpRevision();
        }
    };

    if (!m_ipc || !m_ipc->isConnected()) {
        applyScreens(detectedScreens, detectedLabels);
        return;
    }

    m_ipc->call(
        PhosphorPlacementIpc::Target::Screens, QLatin1StringView("list"), {}, this,
        [this, gen, detectedScreens, detectedLabels, applyScreens](const PhosphorIpc::IpcReply& reply) {
            if (gen != m_screensGen) {
                return;
            }
            QStringList screens = detectedScreens;
            QHash<QString, QString> labels = detectedLabels;
            if (!reply.isError() && reply.result.isArray()) {
                const QList<PhosphorPlacementIpc::ScreenInfo> monitors =
                    PhosphorPlacementIpc::listFromJson<PhosphorPlacementIpc::ScreenInfo>(reply.result.toArray());
                QStringList ipcScreens;
                QHash<QString, QString> ipcLabels;
                for (const PhosphorPlacementIpc::ScreenInfo& monitor : monitors) {
                    if (!monitor.parts.isEmpty()) {
                        for (const PhosphorPlacementIpc::ScreenPart& part : monitor.parts) {
                            const QString canonical =
                                PhosphorEngineRuntime::Settings::canonicalPerScreenKey(part.screen);
                            if (!canonical.isEmpty() && !ipcScreens.contains(canonical)) {
                                ipcScreens.append(canonical);
                                ipcLabels.insert(canonical, !part.name.isEmpty() ? part.name : canonical);
                            }
                        }
                        continue;
                    }
                    const QString canonical = PhosphorEngineRuntime::Settings::canonicalPerScreenKey(monitor.screen);
                    if (!canonical.isEmpty() && !ipcScreens.contains(canonical)) {
                        ipcScreens.append(canonical);
                        const QString label = !monitor.name.isEmpty()
                            ? monitor.name
                            : (!monitor.output.isEmpty() ? monitor.output : canonical);
                        ipcLabels.insert(canonical, label);
                    }
                }
                if (!ipcScreens.isEmpty()) {
                    screens = std::move(ipcScreens);
                    labels = std::move(ipcLabels);
                }
            }
            applyScreens(screens, labels);
        });
}

} // namespace PhosphorPlacementScrolling
