// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "placementsettingsnamespace.h"

#include <QObject>
#include <QVariantList>

namespace PhosphorEngineRuntime {
class ISettings;
} // namespace PhosphorEngineRuntime

namespace PhosphorPlacementSettings {

/// The trigger lists of the snapping pages: drag activation, zone span and
/// snap assist. The Snapping pages (simple, Overlay and Window) give it to
/// their QML as their `triggers` part (ConfigPage::parts), so one object
/// serves all three.
///
/// A trigger list is not a plain setting of a page. The storage form holds a
/// DragModifier enum and the QML widgets take a Qt modifier bitmask, so each
/// list has a hand-written setter that converts it (TriggerUtils). The drag
/// activation list also holds the AlwaysActive sentinel, which the page shows
/// as the "Activate on every drag" switch (alwaysActivateOnDrag) and not as a
/// chip of the list.
///
/// Dirty tracking: the trigger lists are Q_PROPERTY on Settings, so the
/// meta-object loop of SettingsSession already drives the dirty mark. This
/// object only forwards the change signals to QML.
class SnappingTriggers : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool alwaysActivateOnDrag READ alwaysActivateOnDrag WRITE setAlwaysActivateOnDrag NOTIFY
                   alwaysActivateOnDragChanged)
    Q_PROPERTY(QVariantList dragActivationTriggers READ dragActivationTriggers WRITE setDragActivationTriggers NOTIFY
                   dragActivationTriggersChanged)
    Q_PROPERTY(QVariantList defaultDragActivationTriggers READ defaultDragActivationTriggers CONSTANT)
    Q_PROPERTY(
        QVariantList zoneSpanTriggers READ zoneSpanTriggers WRITE setZoneSpanTriggers NOTIFY zoneSpanTriggersChanged)
    Q_PROPERTY(QVariantList defaultZoneSpanTriggers READ defaultZoneSpanTriggers CONSTANT)
    Q_PROPERTY(QVariantList snapAssistTriggers READ snapAssistTriggers WRITE setSnapAssistTriggers NOTIFY
                   snapAssistTriggersChanged)
    Q_PROPERTY(QVariantList defaultSnapAssistTriggers READ defaultSnapAssistTriggers CONSTANT)

public:
    explicit SnappingTriggers(ISettings& settings, QObject* parent = nullptr);

    bool alwaysActivateOnDrag() const;
    QVariantList dragActivationTriggers() const;
    QVariantList defaultDragActivationTriggers() const;
    QVariantList zoneSpanTriggers() const;
    QVariantList defaultZoneSpanTriggers() const;
    QVariantList snapAssistTriggers() const;
    QVariantList defaultSnapAssistTriggers() const;

    void setAlwaysActivateOnDrag(bool enabled);
    void setDragActivationTriggers(const QVariantList& triggers);
    void setZoneSpanTriggers(const QVariantList& triggers);
    void setSnapAssistTriggers(const QVariantList& triggers);

Q_SIGNALS:
    void alwaysActivateOnDragChanged();
    void dragActivationTriggersChanged();
    void zoneSpanTriggersChanged();
    void snapAssistTriggersChanged();

private:
    ISettings* m_settings = nullptr;
    /// The last alwaysActivateOnDrag, so that the forwarder emits
    /// alwaysActivateOnDragChanged only when the derived value changes.
    bool m_lastAlwaysActiveOnDrag = false;
    /// The last drag activation list without the sentinel. A change of the
    /// switch alone moves the sentinel but leaves this list the same, so the
    /// forwarder emits dragActivationTriggersChanged only when it differs.
    QVariantList m_lastDragActivationTriggers;
};

} // namespace PhosphorPlacementSettings
