// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "scrollingtriggers.h"
#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ISettings.h>
#include "utils/triggerutils.h"

namespace PhosphorPlacementSettings {

ScrollingTriggers::ScrollingTriggers(ISettings& settings, QObject* parent)
    : QObject(parent)
    , m_settings(&settings)
{
    m_lastAlwaysReinsertIntoStrip = alwaysReinsertIntoStrip();
    m_lastScrollingDragInsertTriggers = scrollingDragInsertTriggers();

    // Cache the AlwaysActive-stripped trigger list so a master-flag toggle
    // (which flips only the sentinel) doesn't re-emit
    // scrollingDragInsertTriggersChanged to QML when the visible list is
    // identical. Symmetric with TilingTriggers.
    connect(m_settings, &ISettings::scrollingDragInsertTriggersChanged, this, [this]() {
        const QVariantList newTriggers = scrollingDragInsertTriggers();
        if (newTriggers != m_lastScrollingDragInsertTriggers) {
            m_lastScrollingDragInsertTriggers = newTriggers;
            Q_EMIT scrollingDragInsertTriggersChanged();
        }
        const bool newAlwaysReinsert = alwaysReinsertIntoStrip();
        if (newAlwaysReinsert != m_lastAlwaysReinsertIntoStrip) {
            m_lastAlwaysReinsertIntoStrip = newAlwaysReinsert;
            Q_EMIT alwaysReinsertIntoStripChanged();
        }
    });

    // Straight forwards, no cached compare: neither wheel list carries a
    // sentinel, so the ISettings NOTIFY already fires exactly when the
    // QML-visible list changes (Settings::writeTriggerList compares the
    // canonicalized before/after and stays silent otherwise).
    connect(m_settings, &ISettings::scrollingWheelFocusTriggersChanged, this,
            &ScrollingTriggers::scrollingWheelFocusTriggersChanged);
    connect(m_settings, &ISettings::scrollingWheelViewTriggersChanged, this,
            &ScrollingTriggers::scrollingWheelViewTriggersChanged);
    // The collision flag is derived from BOTH lists, so it re-evaluates on
    // either. Cached and compared rather than forwarded, because most edits to
    // one list leave the answer alone and the banner should not re-announce
    // itself on every keystroke of an unrelated rebind.
    m_lastWheelTriggersCollide = wheelTriggersCollide();
    const auto reEvaluateCollision = [this] {
        const bool collides = wheelTriggersCollide();
        if (collides != m_lastWheelTriggersCollide) {
            m_lastWheelTriggersCollide = collides;
            Q_EMIT wheelTriggersCollideChanged();
        }
    };
    connect(m_settings, &ISettings::scrollingWheelFocusTriggersChanged, this, reEvaluateCollision);
    connect(m_settings, &ISettings::scrollingWheelViewTriggersChanged, this, reEvaluateCollision);
}

bool ScrollingTriggers::wheelTriggersCollide() const
{
    // Compared in STORAGE form, which is what the effect matches on. The
    // QML-facing bitmask conversion is lossy for values the editor cannot
    // render, so two entries could look different there and still be the same
    // chord to anyTriggerHeldExact.
    const QVariantList focus = m_settings->scrollingWheelFocusTriggers();
    const QVariantList view = m_settings->scrollingWheelViewTriggers();
    for (const QVariant& f : focus) {
        if (view.contains(f)) {
            return true;
        }
    }
    return false;
}

QVariantList ScrollingTriggers::scrollingWheelFocusTriggers() const
{
    return TriggerUtils::convertTriggersForQml(m_settings->scrollingWheelFocusTriggers());
}

QVariantList ScrollingTriggers::defaultScrollingWheelFocusTriggers() const
{
    return TriggerUtils::convertTriggersForQml(ConfigDefaults::scrollingWheelFocusTriggers());
}

QVariantList ScrollingTriggers::scrollingWheelViewTriggers() const
{
    return TriggerUtils::convertTriggersForQml(m_settings->scrollingWheelViewTriggers());
}

QVariantList ScrollingTriggers::defaultScrollingWheelViewTriggers() const
{
    return TriggerUtils::convertTriggersForQml(ConfigDefaults::scrollingWheelViewTriggers());
}

void ScrollingTriggers::setScrollingWheelFocusTriggers(const QVariantList& triggers)
{
    const QVariantList next = TriggerUtils::convertTriggersForStorage(triggers);
    if (m_settings->scrollingWheelFocusTriggers() != next) {
        m_settings->setScrollingWheelFocusTriggers(next);
    }
}

void ScrollingTriggers::setScrollingWheelViewTriggers(const QVariantList& triggers)
{
    const QVariantList next = TriggerUtils::convertTriggersForStorage(triggers);
    if (m_settings->scrollingWheelViewTriggers() != next) {
        m_settings->setScrollingWheelViewTriggers(next);
    }
}

bool ScrollingTriggers::alwaysReinsertIntoStrip() const
{
    return TriggerUtils::hasAlwaysActiveTrigger(m_settings->scrollingDragInsertTriggers());
}

QVariantList ScrollingTriggers::scrollingDragInsertTriggers() const
{
    // Strip the AlwaysActive sentinel BEFORE converting so QML never sees a
    // phantom "no-modifier, no-mouse-button" chip when the master toggle is
    // on, because convertTriggersForQml is lossy on AlwaysActive (modifier 8 →
    // bitmask 0). Same contract as the tiling twin.
    return TriggerUtils::convertTriggersForQml(
        TriggerUtils::stripAlwaysActiveTrigger(m_settings->scrollingDragInsertTriggers()));
}

QVariantList ScrollingTriggers::defaultScrollingDragInsertTriggers() const
{
    return TriggerUtils::convertTriggersForQml(ConfigDefaults::scrollingDragInsertTriggers());
}

void ScrollingTriggers::setAlwaysReinsertIntoStrip(bool enabled)
{
    if (alwaysReinsertIntoStrip() == enabled) {
        return;
    }
    const QVariantList next = TriggerUtils::applyAlwaysActiveToggle(m_settings->scrollingDragInsertTriggers(), enabled,
                                                                    ConfigDefaults::scrollingDragInsertTriggers());
    m_settings->setScrollingDragInsertTriggers(next);
}

void ScrollingTriggers::setScrollingDragInsertTriggers(const QVariantList& triggers)
{
    const QVariantList next = TriggerUtils::normaliseExplicitEdit(triggers, alwaysReinsertIntoStrip());
    if (m_settings->scrollingDragInsertTriggers() != next) {
        m_settings->setScrollingDragInsertTriggers(next);
    }
}

} // namespace PhosphorPlacementSettings
