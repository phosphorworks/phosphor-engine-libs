// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "placementsettingsnamespace.h"

#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

namespace PhosphorTiles {
class AlgorithmRegistry;
}

namespace PhosphorEngineRuntime {
class ISettings;
} // namespace PhosphorEngineRuntime

namespace PhosphorPlacementSettings {

/// The tiling algorithm catalog and the tuning of each algorithm: the
/// `tuning` part of Tiling > Algorithm and of the simple Tiling page
/// (ConfigPage::parts).
///
/// The tuning of an algorithm (split ratio, master count, max windows and the
/// custom parameters of a script) is not a plain setting of the pages. Each
/// algorithm keeps its own values in one per-algorithm map, and the setters
/// here clamp the value and write the whole slot of the algorithm, so they
/// stay hand-written.
///
/// The ranges of the three built-in values come from the schema, through
/// ConfigPage::meta().
class AlgorithmTuning : public QObject
{
    Q_OBJECT

    /// The algorithms of the catalog, as AlgorithmService gives them.
    Q_PROPERTY(QVariantList algorithms READ algorithms NOTIFY algorithmsChanged)

public:
    /// @p algorithms gives the catalog. The owner emits algorithmsChanged()
    /// when the catalog changes.
    explicit AlgorithmTuning(ISettings& settings, PhosphorTiles::AlgorithmRegistry& registry,
                             std::function<QVariantList()> algorithms, QObject* parent = nullptr);

    QVariantList algorithms() const;

    /// Return the currently saved custom-param values for @p algorithmId,
    /// merged with the algorithm's defaults for any unset keys. Empty list
    /// if the algorithm doesn't declare custom params.
    Q_INVOKABLE QVariantList customParamsForAlgorithm(const QString& algorithmId) const;

    /// Persist a custom param, coercing the value to the declared type
    /// (`number` clamps to min/max, `enum` validates options). Emits
    /// `customParamChanged(algorithmId, paramName)` on successful write;
    /// `changed()` drives page dirty tracking via SettingsSession.
    Q_INVOKABLE void setCustomParam(const QString& algorithmId, const QString& paramName, const QVariant& value);

    /// Per-algorithm built-in tuning (split ratio, master count, max windows).
    /// Each algorithm keeps its own values, mirroring the daemon's
    /// per-algorithm save/restore (AutotileConfig::AlgorithmSettings). Returns
    /// a map with keys "splitRatio", "masterCount", "maxWindows". Split ratio
    /// and max windows fall back to the algorithm's declared defaults; master
    /// count falls back to the global default (algorithms don't declare one).
    /// All values are clamped to their configured ranges.
    Q_INVOKABLE QVariantMap algorithmSettingsFor(const QString& algorithmId) const;

    /// Persist a per-algorithm built-in value (clamped to its allowed range),
    /// writing ONLY the per-algorithm entry — never the global current value.
    /// The daemon restores the per-algorithm entry into the active config, so
    /// writing the global here would let the daemon's switch-time save clobber
    /// a sibling algorithm's slot. Emits `changed` for dirty tracking.
    Q_INVOKABLE void setAlgorithmSplitRatio(const QString& algorithmId, qreal value);
    Q_INVOKABLE void setAlgorithmMasterCount(const QString& algorithmId, int value);
    Q_INVOKABLE void setAlgorithmMaxWindows(const QString& algorithmId, int value);

Q_SIGNALS:
    void algorithmsChanged();
    /// The per-algorithm map changed, by a write here or from outside (a
    /// Discard, a profile switch, the other page).
    void perAlgorithmSettingsChanged();
    void customParamChanged(const QString& algorithmId, const QString& paramName);

    /// A write here changed the per-algorithm map. The composition root
    /// connects it to the dirty tracking of SettingsSession.
    void changed();

private:
    QVariantMap savedCustomParams(const QString& algorithmId) const;
    /// The algorithm's own default for @p key (split ratio / master count /
    /// max windows), clamped exactly as algorithmSettingsFor() seeds it.
    QVariant algorithmFieldDefault(const QString& algorithmId, QLatin1String key) const;
    /// True when @p value equals algorithmFieldDefault() for @p key.
    /// Unknown keys are never defaults.
    bool fieldMatchesAlgorithmDefault(const QString& algorithmId, QLatin1String key, const QVariant& value) const;
    /// Read-modify-write a single key in the per-algorithm settings entry,
    /// preserving the other keys (incl. customParams). Always stores a fully
    /// materialized slot (untouched fields filled with the algorithm's own
    /// defaults) because the Settings sanitize pass refills missing fields
    /// with the generic schema defaults, which are wrong for algorithms whose
    /// own defaults differ. A slot whose every field matches the algorithm's
    /// defaults (and has no customParams) is pruned instead, so an
    /// uncustomized algorithm never surfaces as a spurious profile-diff row.
    /// Returns false (no-op) when nothing changed on disk.
    bool writeAlgorithmField(const QString& algorithmId, QLatin1String key, const QVariant& value);

    ISettings* m_settings = nullptr;
    PhosphorTiles::AlgorithmRegistry* m_registry = nullptr;
    std::function<QVariantList()> m_algorithms;
};

} // namespace PhosphorPlacementSettings
