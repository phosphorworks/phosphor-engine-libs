// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "snappingtriggers.h"
#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ISettings.h>
#include "utils/triggerutils.h"

namespace PhosphorPlacementSettings {

SnappingTriggers::SnappingTriggers(ISettings& settings, QObject* parent)
    : QObject(parent)
    , m_settings(&settings)
{
    m_lastAlwaysActiveOnDrag = alwaysActivateOnDrag();
    m_lastDragActivationTriggers = dragActivationTriggers();

    // Forward ISettings NOTIFY signals to the QML-facing Q_PROPERTY signals.
    // alwaysActivateOnDrag is derived from the drag-trigger list, so it only
    // fires when the AlwaysActive modifier actually comes or goes. The
    // QML-facing trigger list is ALSO derived (AlwaysActive sentinel
    // stripped) — toggling only the master flag flips the sentinel but
    // leaves the QML-visible list unchanged, so cache the stripped list
    // and only emit when it actually differs.
    connect(m_settings, &ISettings::dragActivationTriggersChanged, this, [this]() {
        const QVariantList newTriggers = dragActivationTriggers();
        if (newTriggers != m_lastDragActivationTriggers) {
            m_lastDragActivationTriggers = newTriggers;
            Q_EMIT dragActivationTriggersChanged();
        }
        const bool newAlwaysActive = alwaysActivateOnDrag();
        if (newAlwaysActive != m_lastAlwaysActiveOnDrag) {
            m_lastAlwaysActiveOnDrag = newAlwaysActive;
            Q_EMIT alwaysActivateOnDragChanged();
        }
    });
    connect(m_settings, &ISettings::zoneSpanTriggersChanged, this, &SnappingTriggers::zoneSpanTriggersChanged);
    connect(m_settings, &ISettings::snapAssistTriggersChanged, this, &SnappingTriggers::snapAssistTriggersChanged);
}

bool SnappingTriggers::alwaysActivateOnDrag() const
{
    return TriggerUtils::hasAlwaysActiveTrigger(m_settings->dragActivationTriggers());
}

QVariantList SnappingTriggers::dragActivationTriggers() const
{
    // The trigger widget doesn't represent the AlwaysActive sentinel — that
    // bit is owned by the master "Activate on every drag" toggle. Surface
    // only the user-configurable non-sentinel entries to QML; the same
    // entries serve double duty as deactivation triggers in always-active
    // mode (see resolveActivationActive).
    return TriggerUtils::convertTriggersForQml(
        TriggerUtils::stripAlwaysActiveTrigger(m_settings->dragActivationTriggers()));
}

QVariantList SnappingTriggers::defaultDragActivationTriggers() const
{
    return TriggerUtils::convertTriggersForQml(ConfigDefaults::dragActivationTriggers());
}

QVariantList SnappingTriggers::zoneSpanTriggers() const
{
    return TriggerUtils::convertTriggersForQml(m_settings->zoneSpanTriggers());
}

QVariantList SnappingTriggers::defaultZoneSpanTriggers() const
{
    return TriggerUtils::convertTriggersForQml(ConfigDefaults::zoneSpanTriggers());
}

QVariantList SnappingTriggers::snapAssistTriggers() const
{
    return TriggerUtils::convertTriggersForQml(m_settings->snapAssistTriggers());
}

QVariantList SnappingTriggers::defaultSnapAssistTriggers() const
{
    return TriggerUtils::convertTriggersForQml(ConfigDefaults::snapAssistTriggers());
}

void SnappingTriggers::setAlwaysActivateOnDrag(bool enabled)
{
    if (alwaysActivateOnDrag() == enabled) {
        return;
    }
    // Centralized in TriggerUtils::applyAlwaysActiveToggle so the
    // sentinel-cap + empty-list fallback dance stays in lockstep with
    // TilingTriggers::setAlwaysReinsertIntoStack. The factory
    // default protects users from a toggle-off + already-empty list
    // collapsing to a no-trigger state.
    const QVariantList next = TriggerUtils::applyAlwaysActiveToggle(m_settings->dragActivationTriggers(), enabled,
                                                                    ConfigDefaults::dragActivationTriggers());
    m_settings->setDragActivationTriggers(next);
    // Settings::dragActivationTriggersChanged drives both
    // dragActivationTriggersChanged and alwaysActivateOnDragChanged via
    // the forwarding connect() in the constructor.
}

void SnappingTriggers::setDragActivationTriggers(const QVariantList& triggers)
{
    // Centralized in TriggerUtils::normaliseExplicitEdit so the
    // strip-then-conditional-remerge sequence stays in lockstep with
    // the tiling controller's equivalent setter.
    const QVariantList next = TriggerUtils::normaliseExplicitEdit(triggers, alwaysActivateOnDrag());
    if (m_settings->dragActivationTriggers() != next) {
        m_settings->setDragActivationTriggers(next);
    }
}

void SnappingTriggers::setZoneSpanTriggers(const QVariantList& triggers)
{
    const QVariantList converted = TriggerUtils::convertTriggersForStorage(triggers);
    if (m_settings->zoneSpanTriggers() != converted) {
        m_settings->setZoneSpanTriggers(converted);
    }
}

void SnappingTriggers::setSnapAssistTriggers(const QVariantList& triggers)
{
    const QVariantList converted = TriggerUtils::convertTriggersForStorage(triggers);
    if (m_settings->snapAssistTriggers() != converted) {
        m_settings->setSnapAssistTriggers(converted);
    }
}

} // namespace PhosphorPlacementSettings
