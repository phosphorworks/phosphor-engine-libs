// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/ConfigPageController.h>

#include <QPointer>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

namespace PhosphorEngineRuntime {
class Settings;
} // namespace PhosphorEngineRuntime

namespace PhosphorPlacementControlCore {
class PlacementControlSession;
class PlacementIpcClient;
} // namespace PhosphorPlacementControlCore

namespace PhosphorTiles {
class AlgorithmRegistry;
class ScriptedAlgorithmLoader;
} // namespace PhosphorTiles

namespace PhosphorPlacementTiling {

/// The General page controller of the `placement-tiling` control module.
///
/// Manages Main area settings (with ScreenBar per-screen overrides), dynamic
/// active-algorithm custom parameters stored in `PerAlgorithmSettings`, and
/// the All screens Resize step setting, plus the reset-exempt mode enable
/// (`tilingEnabled`) and default algorithm (`defaultAlgorithm`) keys so staged
/// Apply and Discard cover the entire Tiling module consistently.
class TilingGeneralController : public PhosphorControl::ConfigPageController
{
    Q_OBJECT

    /// Incremented whenever any value, per-screen override, baseline, or
    /// algorithm metadata changes so QML bindings re-evaluate reactively.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    /// Screen selector entries (`[{id, label}]`) for Phosphor.Design.ScreenBar.
    Q_PROPERTY(QVariantList screens READ screens NOTIFY screensChanged)
    /// Canonical screen id selected in ScreenBar, or empty for "All screens".
    Q_PROPERTY(QString currentScreen READ currentScreen WRITE setCurrentScreen NOTIFY currentScreenChanged)
    /// True when `currentScreen` is non-empty and carries per-screen overrides
    /// for the Main area / algorithm sub-domain.
    Q_PROPERTY(bool currentScreenModified READ currentScreenModified NOTIFY revisionChanged)
    /// Effective algorithm id for the active scope (empty when none is active).
    Q_PROPERTY(QString activeAlgorithmId READ activeAlgorithmId NOTIFY activeAlgorithmChanged)
    /// Display name of the effective algorithm (empty when none is active).
    Q_PROPERTY(QString activeAlgorithmName READ activeAlgorithmName NOTIFY activeAlgorithmChanged)
    Q_PROPERTY(bool activeSupportsSplitRatio READ activeSupportsSplitRatio NOTIFY activeAlgorithmChanged)
    Q_PROPERTY(bool activeSupportsMasterCount READ activeSupportsMasterCount NOTIFY activeAlgorithmChanged)
    Q_PROPERTY(bool activeSupportsSingleWindow READ activeSupportsSingleWindow NOTIFY activeAlgorithmChanged)
    /// Static custom parameter descriptors for `activeAlgorithmId`.
    /// Live values and modified states are queried via `customParamValue()` and
    /// `isCustomParamModified()` so editing a value never rebuilds delegates.
    Q_PROPERTY(QVariantList customParams READ customParams NOTIFY customParamsChanged)
    /// Live normalized preview rectangles (`[{x, y, w, h, focused}]`) for the
    /// active algorithm and current scoped tuning values.
    Q_PROPERTY(QVariantList previewWindows READ previewWindows NOTIFY previewChanged)

public:
    TilingGeneralController(PhosphorControl::ConfigValueSource& source, PhosphorEngineRuntime::Settings& settings,
                            PhosphorPlacementControlCore::PlacementControlSession& session,
                            PhosphorTiles::AlgorithmRegistry& algorithmRegistry,
                            PhosphorTiles::ScriptedAlgorithmLoader& scriptLoader, QObject* parent = nullptr);
    ~TilingGeneralController() override;

    static const QList<PhosphorControl::ConfigEntry>& pageEntries();

    int revision() const
    {
        return m_revision;
    }

    QVariantList screens() const
    {
        return m_screens;
    }

    QString currentScreen() const
    {
        return m_currentScreen;
    }
    void setCurrentScreen(const QString& screenId);

    bool currentScreenModified() const;

    QString activeAlgorithmId() const
    {
        return m_activeAlgorithmId;
    }

    QString activeAlgorithmName() const
    {
        return m_activeAlgorithmName;
    }

    bool activeSupportsSplitRatio() const
    {
        return m_activeSupportsSplitRatio;
    }

    bool activeSupportsMasterCount() const
    {
        return m_activeSupportsMasterCount;
    }

    bool activeSupportsSingleWindow() const
    {
        return m_activeSupportsSingleWindow;
    }

    QVariantList customParams() const
    {
        return m_customParams;
    }

    QVariantList previewWindows() const
    {
        return m_previewWindows;
    }

    /// True when the global setting at @p anchor differs from its schema default.
    Q_INVOKABLE bool isModifiedFromDefault(const QString& anchor) const;

    /// Effective value for @p anchor in `currentScreen` scope (screen override
    /// when present, else global config value).
    Q_INVOKABLE QVariant effectiveValue(const QString& anchor) const;

    /// Writes @p value for @p anchor into `currentScreen`'s per-screen override
    /// when scoped to a screen and @p anchor is per-screen, else into the global
    /// config key.
    Q_INVOKABLE void setScopedValue(const QString& anchor, const QVariant& value);

    /// True when the row at @p anchor shows a reset button: overridden on
    /// `currentScreen` when scoped, else modified from schema default globally.
    Q_INVOKABLE bool isRowModified(const QString& anchor) const;

    /// Resets the single row at @p anchor: removes only that key from
    /// `currentScreen`'s per-screen overrides when scoped, else resets the
    /// global key to its schema default.
    Q_INVOKABLE void resetRow(const QString& anchor);

    /// Clears all algorithm-subset per-screen overrides for @p screenId
    /// (preserving unified per-screen gap overrides).
    Q_INVOKABLE void resetScreenOverrides(const QString& screenId);

    /// Effective live value for custom parameter @p paramName of `activeAlgorithmId`.
    Q_INVOKABLE QVariant customParamValue(const QString& paramName) const;

    /// True when custom parameter @p paramName of `activeAlgorithmId` differs
    /// from its declared default value.
    Q_INVOKABLE bool isCustomParamModified(const QString& paramName) const;

    /// Sets custom parameter @p paramName for `activeAlgorithmId` in
    /// `PerAlgorithmSettings`, coercing and validating against the algorithm's
    /// declared parameter metadata.
    Q_INVOKABLE void setCustomParam(const QString& paramName, const QVariant& value);

    /// Resets custom parameter @p paramName for `activeAlgorithmId` back to its
    /// declared default value.
    Q_INVOKABLE void resetCustomParam(const QString& paramName);

    bool isDirty() const override;
    void discard() override;
    void resetToDefaults() override;

Q_SIGNALS:
    void revisionChanged();
    void screensChanged();
    void currentScreenChanged();
    void activeAlgorithmChanged();
    void customParamsChanged();
    void previewChanged();

private:
    void refreshScreens();
    QVariantMap currentAlgorithmOverrides(const QString& screenId) const;
    void rebuildActiveAlgorithmState();
    void rebuildCustomParams();
    void rebuildPreview();
    void bumpRevision();

    PhosphorEngineRuntime::Settings& m_settings;
    PhosphorPlacementControlCore::PlacementControlSession& m_session;
    QPointer<PhosphorPlacementControlCore::PlacementIpcClient> m_ipc;
    PhosphorTiles::AlgorithmRegistry& m_algorithmRegistry;
    PhosphorTiles::ScriptedAlgorithmLoader& m_scriptLoader;

    int m_revision = 0;
    QVariantList m_screens;
    QString m_currentScreen;

    QString m_activeAlgorithmId;
    QString m_activeAlgorithmName;
    bool m_activeSupportsSplitRatio = true;
    bool m_activeSupportsMasterCount = true;
    bool m_activeSupportsSingleWindow = false;
    QVariantList m_customParams;
    QVariantList m_previewWindows;
    quint64 m_screensGen = 0;
};

} // namespace PhosphorPlacementTiling
