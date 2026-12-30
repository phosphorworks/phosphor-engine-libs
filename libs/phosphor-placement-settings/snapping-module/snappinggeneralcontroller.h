// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/ConfigPageController.h>

#include <QString>
#include <QStringList>
#include <QVariantList>

namespace PhosphorPlacementSnapping {

/// The General page controller of the `placement-snapping` control module.
///
/// Manages the 9 settings shown on Snapping > General (Zone spanning, Snap
/// assist, and Layouts) plus the reset-exempt mode enable (`snappingEnabled`)
/// and default layout (`snappingDefaultLayout`) keys so staged Apply and
/// Discard cover the entire Snapping module consistently.
class SnappingGeneralController : public PhosphorControl::ConfigPageController
{
    Q_OBJECT

    /// Incremented whenever any value or baseline changes so QML bindings to
    /// isModifiedFromDefault() and triggerLabels() re-evaluate reactively.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    /// Maximum triggers allowed per action (matches ConfigDefaults::maxTriggersPerAction()).
    Q_PROPERTY(int maxTriggers READ maxTriggers CONSTANT)

public:
    explicit SnappingGeneralController(PhosphorControl::ConfigValueSource& source, QObject* parent = nullptr);
    ~SnappingGeneralController() override;

    static const QList<PhosphorControl::ConfigEntry>& pageEntries();

    int revision() const
    {
        return m_revision;
    }

    int maxTriggers() const;

    /// True when the current value of @p anchor differs from its schema default.
    /// Drives the per-row reset button on Phosphor.Design.SettingRow.
    Q_INVOKABLE bool isModifiedFromDefault(const QString& anchor) const;

    /// Returns the stored trigger list at @p anchor formatted for
    /// Phosphor.Design.TriggerList (array of keycap string arrays, e.g.
    /// `[["Ctrl", "Alt"], ["Middle"]]`).
    Q_INVOKABLE QVariantList triggerLabels(const QString& anchor) const;

    /// Replaces the trigger at @p index (or appends when @p index is out of
    /// range and below maxTriggers) with a trigger encoded from the Qt
    /// @p modifierMask and Qt @p mouseButton bitmask.
    Q_INVOKABLE void setTrigger(const QString& anchor, int index, int modifierMask, int mouseButton);

    /// Removes the trigger at @p index when more than one trigger exists.
    Q_INVOKABLE void removeTrigger(const QString& anchor, int index);

    /// Resets only the visible settings of Snapping > General to schema
    /// defaults, leaving reset-exempt mode-enable and default-layout keys intact.
    void resetToDefaults() override;

Q_SIGNALS:
    void revisionChanged();

private:
    void bumpRevision();

    int m_revision = 0;
};

} // namespace PhosphorPlacementSnapping
