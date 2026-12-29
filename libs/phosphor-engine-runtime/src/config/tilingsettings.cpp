// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/TilingSettings.h>

#include "config/settings/settings_detail.h"
#include "config/settingsfacade_p.h"

#include <PhosphorConfig/IBackend.h>
#include <PhosphorConfig/Store.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>
#include <PhosphorLayoutApi/ModeId.h>

namespace PhosphorEngineRuntime {

using namespace settings_facade_detail;

TilingSettings::TilingSettings(PhosphorConfig::IBackend* backend, QObject* parent)
    : QObject(parent)
    , m_backend(backend)
    , m_store(std::make_unique<PhosphorConfig::Store>(backend, buildSchema(backend), this))
    , m_lastSnapshot(snapshotNotifyProperties(this))
{
}

TilingSettings::~TilingSettings() = default;

PhosphorConfig::Schema TilingSettings::buildSchema(const PhosphorConfig::IBackend* backend)
{
    PhosphorConfig::Schema schema;
    schema.version = schemaVersionForBackend(backend);
    schema.versionKey = ConfigKeys::versionKey();

    appendAutotilingSchema(schema);
    appendOrderingSchema(schema);
    return schema;
}

bool TilingSettings::autotileEnabled() const
{
    if (const auto overrideVal = readEnabledModesEntry(m_backend, QString(PhosphorLayout::ModeId::Autotile))) {
        return *overrideVal;
    }
    return m_store->read<bool>(ConfigDefaults::tilingGroup(), ConfigDefaults::enabledKey());
}

void TilingSettings::setAutotileEnabled(bool enabled)
{
    const bool effectiveBefore = autotileEnabled();
    const bool legacyBefore = m_store->read<bool>(ConfigDefaults::tilingGroup(), ConfigDefaults::enabledKey());
    m_store->write(ConfigDefaults::tilingGroup(), ConfigDefaults::enabledKey(), enabled);
    const bool legacyChanged =
        m_store->read<bool>(ConfigDefaults::tilingGroup(), ConfigDefaults::enabledKey()) != legacyBefore;
    const bool mapChanged = syncEnabledModesIfPresent(m_backend, QString(PhosphorLayout::ModeId::Autotile), enabled);
    const bool effectiveAfter = autotileEnabled();
    if (!legacyChanged && !mapChanged && effectiveAfter == effectiveBefore) {
        return;
    }
    updateSnapshotProperty(this, m_lastSnapshot, "autotileEnabled");
    if (effectiveAfter != effectiveBefore) {
        Q_EMIT autotileEnabledChanged();
    }
    Q_EMIT settingsChanged();
}

QString TilingSettings::defaultAutotileAlgorithm() const
{
    return m_store->read<QString>(ConfigDefaults::tilingAlgorithmGroup(), ConfigDefaults::defaultKey());
}

void TilingSettings::setDefaultAutotileAlgorithm(const QString& algorithm)
{
    writeScalar<QString>(*m_store, this, m_lastSnapshot, "defaultAutotileAlgorithm",
                         ConfigDefaults::tilingAlgorithmGroup(), ConfigDefaults::defaultKey(), algorithm,
                         &TilingSettings::defaultAutotileAlgorithmChanged);
}

qreal TilingSettings::autotileSplitRatio() const
{
    return m_store->read<double>(ConfigDefaults::tilingAlgorithmGroup(), ConfigDefaults::splitRatioKey());
}

void TilingSettings::setAutotileSplitRatio(qreal ratio)
{
    writeDouble(*m_store, this, m_lastSnapshot, "autotileSplitRatio", ConfigDefaults::tilingAlgorithmGroup(),
                ConfigDefaults::splitRatioKey(), ratio, &TilingSettings::autotileSplitRatioChanged);
}

qreal TilingSettings::autotileSplitRatioStep() const
{
    return m_store->read<double>(ConfigDefaults::tilingAlgorithmGroup(), ConfigDefaults::splitRatioStepKey());
}

void TilingSettings::setAutotileSplitRatioStep(qreal step)
{
    writeDouble(*m_store, this, m_lastSnapshot, "autotileSplitRatioStep", ConfigDefaults::tilingAlgorithmGroup(),
                ConfigDefaults::splitRatioStepKey(), step, &TilingSettings::autotileSplitRatioStepChanged);
}

int TilingSettings::autotileMasterCount() const
{
    return m_store->read<int>(ConfigDefaults::tilingAlgorithmGroup(), ConfigDefaults::masterCountKey());
}

void TilingSettings::setAutotileMasterCount(int count)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "autotileMasterCount", ConfigDefaults::tilingAlgorithmGroup(),
                     ConfigDefaults::masterCountKey(), count, &TilingSettings::autotileMasterCountChanged);
}

int TilingSettings::autotileMaxWindows() const
{
    return m_store->read<int>(ConfigDefaults::tilingAlgorithmGroup(), ConfigDefaults::maxWindowsKey());
}

void TilingSettings::setAutotileMaxWindows(int max)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "autotileMaxWindows", ConfigDefaults::tilingAlgorithmGroup(),
                     ConfigDefaults::maxWindowsKey(), max, &TilingSettings::autotileMaxWindowsChanged);
}

QVariantMap TilingSettings::autotilePerAlgorithmSettings() const
{
    return m_store->read<QVariantMap>(ConfigDefaults::tilingAlgorithmGroup(),
                                      ConfigDefaults::perAlgorithmSettingsKey());
}

void TilingSettings::setAutotilePerAlgorithmSettings(const QVariantMap& settings)
{
    writeScalar<QVariantMap>(*m_store, this, m_lastSnapshot, "autotilePerAlgorithmSettings",
                             ConfigDefaults::tilingAlgorithmGroup(), ConfigDefaults::perAlgorithmSettingsKey(),
                             settings, &TilingSettings::autotilePerAlgorithmSettingsChanged);
}

AutotileSingleWindowAspect TilingSettings::autotileSingleWindowAspect() const
{
    return static_cast<AutotileSingleWindowAspect>(
        m_store->read<int>(ConfigDefaults::tilingAlgorithmGroup(), ConfigDefaults::singleWindowAspectKey()));
}

int TilingSettings::autotileSingleWindowAspectInt() const
{
    return static_cast<int>(autotileSingleWindowAspect());
}

void TilingSettings::setAutotileSingleWindowAspect(AutotileSingleWindowAspect aspect)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "autotileSingleWindowAspect",
                     ConfigDefaults::tilingAlgorithmGroup(), ConfigDefaults::singleWindowAspectKey(),
                     static_cast<int>(aspect), &TilingSettings::autotileSingleWindowAspectChanged);
}

void TilingSettings::setAutotileSingleWindowAspectInt(int aspect)
{
    if (aspect >= ConfigDefaults::autotileSingleWindowAspectMin()
        && aspect <= ConfigDefaults::autotileSingleWindowAspectMax()) {
        setAutotileSingleWindowAspect(static_cast<AutotileSingleWindowAspect>(aspect));
    }
}

AutotileInsertPosition TilingSettings::autotileInsertPosition() const
{
    return static_cast<AutotileInsertPosition>(
        m_store->read<int>(ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::insertPositionKey()));
}

int TilingSettings::autotileInsertPositionInt() const
{
    return static_cast<int>(autotileInsertPosition());
}

void TilingSettings::setAutotileInsertPosition(AutotileInsertPosition position)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "autotileInsertPosition", ConfigDefaults::tilingBehaviorGroup(),
                     ConfigDefaults::insertPositionKey(), static_cast<int>(position),
                     &TilingSettings::autotileInsertPositionChanged);
}

void TilingSettings::setAutotileInsertPositionInt(int position)
{
    if (position >= ConfigDefaults::autotileInsertPositionMin()
        && position <= ConfigDefaults::autotileInsertPositionMax()) {
        setAutotileInsertPosition(static_cast<AutotileInsertPosition>(position));
    }
}

bool TilingSettings::autotileFocusNewWindows() const
{
    return m_store->read<bool>(ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::focusNewWindowsKey());
}

void TilingSettings::setAutotileFocusNewWindows(bool enabled)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "autotileFocusNewWindows", ConfigDefaults::tilingBehaviorGroup(),
                      ConfigDefaults::focusNewWindowsKey(), enabled, &TilingSettings::autotileFocusNewWindowsChanged);
}

bool TilingSettings::autotileFocusFollowsMouse() const
{
    return m_store->read<bool>(ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::focusFollowsMouseKey());
}

void TilingSettings::setAutotileFocusFollowsMouse(bool enabled)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "autotileFocusFollowsMouse",
                      ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::focusFollowsMouseKey(), enabled,
                      &TilingSettings::autotileFocusFollowsMouseChanged);
}

bool TilingSettings::autotileSmartGaps() const
{
    return m_store->read<bool>(ConfigDefaults::tilingGapsGroup(), ConfigDefaults::smartGapsKey());
}

void TilingSettings::setAutotileSmartGaps(bool enabled)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "autotileSmartGaps", ConfigDefaults::tilingGapsGroup(),
                      ConfigDefaults::smartGapsKey(), enabled, &TilingSettings::autotileSmartGapsChanged);
}

bool TilingSettings::autotileRespectMinimumSize() const
{
    return m_store->read<bool>(ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::respectMinimumSizeKey());
}

void TilingSettings::setAutotileRespectMinimumSize(bool respect)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "autotileRespectMinimumSize",
                      ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::respectMinimumSizeKey(), respect,
                      &TilingSettings::autotileRespectMinimumSizeChanged);
}

bool TilingSettings::autotileRestoreFloatedWindowsOnLogin() const
{
    return m_store->read<bool>(ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::restoreFloatedOnLoginKey());
}

void TilingSettings::setAutotileRestoreFloatedWindowsOnLogin(bool restore)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "autotileRestoreFloatedWindowsOnLogin",
                      ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::restoreFloatedOnLoginKey(), restore,
                      &TilingSettings::autotileRestoreFloatedWindowsOnLoginChanged);
}

bool TilingSettings::autotileKeepFloatingAbove() const
{
    return m_store->read<bool>(ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::keepFloatingAboveKey());
}

void TilingSettings::setAutotileKeepFloatingAbove(bool keep)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "autotileKeepFloatingAbove",
                      ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::keepFloatingAboveKey(), keep,
                      &TilingSettings::autotileKeepFloatingAboveChanged);
}

StickyWindowHandling TilingSettings::autotileStickyWindowHandling() const
{
    return static_cast<StickyWindowHandling>(
        m_store->read<int>(ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::stickyWindowHandlingKey()));
}

int TilingSettings::autotileStickyWindowHandlingInt() const
{
    return static_cast<int>(autotileStickyWindowHandling());
}

void TilingSettings::setAutotileStickyWindowHandling(StickyWindowHandling handling)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "autotileStickyWindowHandling",
                     ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::stickyWindowHandlingKey(),
                     static_cast<int>(handling), &TilingSettings::autotileStickyWindowHandlingChanged);
}

void TilingSettings::setAutotileStickyWindowHandlingInt(int handling)
{
    if (handling >= static_cast<int>(StickyWindowHandling::TreatAsNormal)
        && handling <= static_cast<int>(StickyWindowHandling::IgnoreAll)) {
        setAutotileStickyWindowHandling(static_cast<StickyWindowHandling>(handling));
    }
}

AutotileDragBehavior TilingSettings::autotileDragBehavior() const
{
    return static_cast<AutotileDragBehavior>(
        m_store->read<int>(ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::dragBehaviorKey()));
}

int TilingSettings::autotileDragBehaviorInt() const
{
    return static_cast<int>(autotileDragBehavior());
}

void TilingSettings::setAutotileDragBehavior(AutotileDragBehavior behavior)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "autotileDragBehavior", ConfigDefaults::tilingBehaviorGroup(),
                     ConfigDefaults::dragBehaviorKey(), static_cast<int>(behavior),
                     &TilingSettings::autotileDragBehaviorChanged);
}

void TilingSettings::setAutotileDragBehaviorInt(int behavior)
{
    if (behavior == static_cast<int>(AutotileDragBehavior::Float)
        || behavior == static_cast<int>(AutotileDragBehavior::Reorder)) {
        setAutotileDragBehavior(static_cast<AutotileDragBehavior>(behavior));
    }
}

AutotileOverflowBehavior TilingSettings::autotileOverflowBehavior() const
{
    return static_cast<AutotileOverflowBehavior>(
        m_store->read<int>(ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::overflowBehaviorKey()));
}

int TilingSettings::autotileOverflowBehaviorInt() const
{
    return static_cast<int>(autotileOverflowBehavior());
}

void TilingSettings::setAutotileOverflowBehavior(AutotileOverflowBehavior behavior)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "autotileOverflowBehavior", ConfigDefaults::tilingBehaviorGroup(),
                     ConfigDefaults::overflowBehaviorKey(), static_cast<int>(behavior),
                     &TilingSettings::autotileOverflowBehaviorChanged);
}

void TilingSettings::setAutotileOverflowBehaviorInt(int behavior)
{
    if (behavior >= static_cast<int>(AutotileOverflowBehavior::Float)
        && behavior <= static_cast<int>(AutotileOverflowBehavior::NextScreenThenDesktop)) {
        setAutotileOverflowBehavior(static_cast<AutotileOverflowBehavior>(behavior));
    }
}

bool TilingSettings::autotileOverflowFollowWindow() const
{
    return m_store->read<bool>(ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::overflowFollowWindowKey());
}

void TilingSettings::setAutotileOverflowFollowWindow(bool follow)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "autotileOverflowFollowWindow",
                      ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::overflowFollowWindowKey(), follow,
                      &TilingSettings::autotileOverflowFollowWindowChanged);
}

QVariantList TilingSettings::autotileDragInsertTriggers() const
{
    return m_store->read<QVariantList>(ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::triggersKey());
}

void TilingSettings::setAutotileDragInsertTriggers(const QVariantList& triggers)
{
    writeScalar<QVariantList>(*m_store, this, m_lastSnapshot, "autotileDragInsertTriggers",
                              ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::triggersKey(), triggers,
                              &TilingSettings::autotileDragInsertTriggersChanged);
}

bool TilingSettings::autotileDragInsertToggle() const
{
    return m_store->read<bool>(ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::toggleActivationKey());
}

void TilingSettings::setAutotileDragInsertToggle(bool enable)
{
    writeScalar<bool>(*m_store, this, m_lastSnapshot, "autotileDragInsertToggle", ConfigDefaults::tilingBehaviorGroup(),
                      ConfigDefaults::toggleActivationKey(), enable, &TilingSettings::autotileDragInsertToggleChanged);
}

int TilingSettings::autotileDragInsertGraceMs() const
{
    return m_store->read<int>(ConfigDefaults::tilingBehaviorGroup(), ConfigDefaults::releaseGraceMsKey());
}

void TilingSettings::setAutotileDragInsertGraceMs(int ms)
{
    writeScalar<int>(*m_store, this, m_lastSnapshot, "autotileDragInsertGraceMs", ConfigDefaults::tilingBehaviorGroup(),
                     ConfigDefaults::releaseGraceMsKey(), ms, &TilingSettings::autotileDragInsertGraceMsChanged);
}

QStringList TilingSettings::tilingAlgorithmOrder() const
{
    return settings_detail::parseCommaList(
        m_store->read<QString>(ConfigDefaults::orderingGroup(), ConfigDefaults::tilingAlgorithmOrderKey()));
}

void TilingSettings::setTilingAlgorithmOrder(const QStringList& order)
{
    const QString before =
        m_store->read<QString>(ConfigDefaults::orderingGroup(), ConfigDefaults::tilingAlgorithmOrderKey());
    m_store->write(ConfigDefaults::orderingGroup(), ConfigDefaults::tilingAlgorithmOrderKey(),
                   order.join(QLatin1Char(',')));
    const QString after =
        m_store->read<QString>(ConfigDefaults::orderingGroup(), ConfigDefaults::tilingAlgorithmOrderKey());
    if (before == after) {
        return;
    }
    updateSnapshotProperty(this, m_lastSnapshot, "tilingAlgorithmOrder");
    Q_EMIT tilingAlgorithmOrderChanged();
    Q_EMIT settingsChanged();
}

bool TilingSettings::save()
{
    return m_store->commit();
}

void TilingSettings::reload()
{
    if (m_backend != nullptr) {
        m_backend->reparseConfiguration();
    }
    syncFromBackend();
}

void TilingSettings::syncFromBackend()
{
    const QVector<QVariant> before = m_lastSnapshot;
    m_lastSnapshot = snapshotNotifyProperties(this);
    if (emitChangedNotifyProperties(this, before, m_lastSnapshot)) {
        Q_EMIT settingsChanged();
    }
}

} // namespace PhosphorEngineRuntime
