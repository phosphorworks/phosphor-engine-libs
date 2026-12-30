// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/ConfigPageController.h>

#include <QHash>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

namespace PhosphorEngineRuntime {
class Settings;
} // namespace PhosphorEngineRuntime

namespace PhosphorPlacementControlCore {
class PlacementControlSession;
class PlacementIpcClient;
} // namespace PhosphorPlacementControlCore

namespace PhosphorPlacementScrolling {

/// Controller for Scrolling > Columns (`placement-scrolling:scrolling-columns`).
///
/// Manages New columns (default column width kind/value/preset, display mode,
/// default window height kind/value/preset — all per-screen overridable),
/// Width and Height preset lists, and Width/Height resize steps.
class ScrollingColumnsController : public PhosphorControl::ConfigPageController
{
    Q_OBJECT

    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(QVariantMap constants READ constants CONSTANT)
    Q_PROPERTY(QVariantList screenItems READ screenItems NOTIFY screensChanged)
    Q_PROPERTY(QString selectedScreen READ selectedScreen WRITE setSelectedScreen NOTIFY selectedScreenChanged)
    Q_PROPERTY(bool currentScreenModified READ currentScreenModified NOTIFY revisionChanged)

public:
    ScrollingColumnsController(PhosphorControl::ConfigValueSource& source, PhosphorEngineRuntime::Settings& settings,
                               PhosphorPlacementControlCore::PlacementControlSession& session,
                               QObject* parent = nullptr);
    ~ScrollingColumnsController() override;

    static const QList<PhosphorControl::ConfigEntry>& pageEntries();

    int revision() const
    {
        return m_revision;
    }

    QVariantMap constants() const;
    QVariantList screenItems() const;

    QString selectedScreen() const
    {
        return m_selectedScreen;
    }
    void setSelectedScreen(const QString& screenId);
    bool currentScreenModified() const;

    Q_INVOKABLE bool isModifiedFromDefault(const QString& anchor) const;
    Q_INVOKABLE QVariant effectiveValue(const QString& anchor) const;
    Q_INVOKABLE void setEffectiveValue(const QString& anchor, const QVariant& value);
    Q_INVOKABLE void resetEffectiveAnchor(const QString& anchor);
    Q_INVOKABLE void clearScreenSizingOverrides(const QString& screenId);

    /// Parses a comma-joined fraction preset string into integer percentages.
    Q_INVOKABLE QVariantList presetPercents(const QString& anchor) const;
    /// Adds a percentage (1..100) to the preset list at @p anchor.
    Q_INVOKABLE void addPresetPercent(const QString& anchor, int percent);
    /// Removes the preset at @p index from the preset list at @p anchor (keeps >= 1).
    Q_INVOKABLE void removePresetAt(const QString& anchor, int index);

    bool isDirty() const override;
    void apply() override;
    void discard() override;
    void resetToDefaults() override;

Q_SIGNALS:
    void revisionChanged();
    void screensChanged();
    void selectedScreenChanged();

private:
    static QString overrideKeyForAnchor(const QString& anchor);
    void clampPresetIndices();
    void bumpRevision();
    void refreshScreens();

    PhosphorEngineRuntime::Settings& m_settings;
    QPointer<PhosphorPlacementControlCore::PlacementIpcClient> m_ipc;
    QStringList m_screens;
    QHash<QString, QString> m_screenLabels;
    QString m_selectedScreen;
    int m_revision = 0;
    quint64 m_screensGen = 0;
};

} // namespace PhosphorPlacementScrolling
