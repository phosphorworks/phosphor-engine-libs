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

/// Controller for Scrolling > General (`placement-scrolling:scrolling-general`).
///
/// Manages Strip direction (with per-screen overrides), View, Columns, Scroll
/// with mouse wheel (with trigger capture and collision detection), and Edge
/// scrolling while dragging, plus reset-exempt `scrollingEnabled` and
/// `scrollingDefaultTemplate` keys so staged Apply/Discard cover the whole
/// Scrolling module consistently.
class ScrollingGeneralController : public PhosphorControl::ConfigPageController
{
    Q_OBJECT

    /// Incremented on any setting, per-screen override, or baseline change so
    /// QML bindings re-evaluate reactively.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    /// Maximum triggers allowed per wheel action.
    Q_PROPERTY(int maxTriggers READ maxTriggers CONSTANT)
    /// True when wheel focus and wheel view trigger lists share an entry.
    Q_PROPERTY(bool wheelTriggersCollide READ wheelTriggersCollide NOTIFY revisionChanged)
    /// Screen items (`[{id, label}]`) available for per-screen strip direction.
    Q_PROPERTY(QVariantList screenItems READ screenItems NOTIFY screensChanged)
    /// Currently selected screen id for the Strip section, or empty for All screens.
    Q_PROPERTY(QString selectedScreen READ selectedScreen WRITE setSelectedScreen NOTIFY selectedScreenChanged)
    /// True when `selectedScreen` carries a per-screen StripAxis override.
    Q_PROPERTY(bool currentScreenModified READ currentScreenModified NOTIFY revisionChanged)

public:
    ScrollingGeneralController(PhosphorControl::ConfigValueSource& source, PhosphorEngineRuntime::Settings& settings,
                               PhosphorPlacementControlCore::PlacementControlSession& session,
                               QObject* parent = nullptr);
    ~ScrollingGeneralController() override;

    static const QList<PhosphorControl::ConfigEntry>& pageEntries();

    int revision() const
    {
        return m_revision;
    }

    int maxTriggers() const;
    bool wheelTriggersCollide() const;
    QVariantList screenItems() const;

    QString selectedScreen() const
    {
        return m_selectedScreen;
    }
    void setSelectedScreen(const QString& screenId);
    bool currentScreenModified() const;

    Q_INVOKABLE bool isModifiedFromDefault(const QString& anchor) const;
    Q_INVOKABLE int effectiveStripAxis() const;
    Q_INVOKABLE void setEffectiveStripAxis(int axis);
    Q_INVOKABLE void clearScreenAxisOverride(const QString& screenId);

    Q_INVOKABLE QVariantList triggerLabels(const QString& anchor) const;
    Q_INVOKABLE void setTrigger(const QString& anchor, int index, int modifierMask, int mouseButton);
    Q_INVOKABLE void removeTrigger(const QString& anchor, int index);

    bool isDirty() const override;
    void apply() override;
    void discard() override;
    void resetToDefaults() override;

Q_SIGNALS:
    void revisionChanged();
    void screensChanged();
    void selectedScreenChanged();

private:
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
