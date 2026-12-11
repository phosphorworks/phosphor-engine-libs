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

/// The scrolling trigger lists: the drag re-insert triggers (the Triggers
/// card of Scrolling > Window) and the two wheel chords, or "scroll keys"
/// (the Focus and view card). Scrolling > Window and the simple Scrolling page
/// give it to their QML as their `triggers` part (ConfigPage::parts). The
/// scrolling twin of SnappingTriggers.
///
/// A trigger list is not a plain setting of a page: each list has a
/// hand-written setter that converts between the storage form and the Qt
/// bitmask that the QML widgets take (TriggerUtils). The drag re-insert list
/// also carries the derived `alwaysReinsertIntoStrip` switch (the AlwaysActive
/// sentinel stored inside the list). The two wheel lists cannot carry that
/// sentinel, because canonicalWheelTriggerList drops it.
///
/// Dirty tracking: all three lists are Q_PROPERTY on Settings, so the
/// meta-object loop of SettingsSession already drives the dirty mark. This
/// object only forwards the change signals to QML, and caches the derived
/// values so that they fire only when they change.
class ScrollingTriggers : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool alwaysReinsertIntoStrip READ alwaysReinsertIntoStrip WRITE setAlwaysReinsertIntoStrip NOTIFY
                   alwaysReinsertIntoStripChanged)
    Q_PROPERTY(QVariantList scrollingDragInsertTriggers READ scrollingDragInsertTriggers WRITE
                   setScrollingDragInsertTriggers NOTIFY scrollingDragInsertTriggersChanged)
    Q_PROPERTY(QVariantList defaultScrollingDragInsertTriggers READ defaultScrollingDragInsertTriggers CONSTANT)
    // The two wheel chords. No AlwaysActive sentinel lives in either list,
    // because "always" is meaningless for a chord whose whole job is to distinguish
    // one wheel gesture from a plain one. So these need none of the strip /
    // merge dance above and are a straight bitmask conversion each way.
    Q_PROPERTY(QVariantList scrollingWheelFocusTriggers READ scrollingWheelFocusTriggers WRITE
                   setScrollingWheelFocusTriggers NOTIFY scrollingWheelFocusTriggersChanged)
    Q_PROPERTY(QVariantList defaultScrollingWheelFocusTriggers READ defaultScrollingWheelFocusTriggers CONSTANT)
    Q_PROPERTY(QVariantList scrollingWheelViewTriggers READ scrollingWheelViewTriggers WRITE
                   setScrollingWheelViewTriggers NOTIFY scrollingWheelViewTriggersChanged)
    Q_PROPERTY(QVariantList defaultScrollingWheelViewTriggers READ defaultScrollingWheelViewTriggers CONSTANT)
    /// True when the two wheel chord lists share an entry.
    ///
    /// Binding the same chord to both is legal and the effect breaks the tie
    /// deterministically (focus is tested before view), but the view binding
    /// is then unreachable, which is the same dead-binding shape the exact
    /// matcher exists to prevent between two DIFFERENT chords. Derived here
    /// rather than in QML so the comparison lives beside the lists it reads.
    Q_PROPERTY(bool wheelTriggersCollide READ wheelTriggersCollide NOTIFY wheelTriggersCollideChanged)

public:
    explicit ScrollingTriggers(ISettings& settings, QObject* parent = nullptr);

    bool alwaysReinsertIntoStrip() const;
    QVariantList scrollingDragInsertTriggers() const;
    QVariantList defaultScrollingDragInsertTriggers() const;

    QVariantList scrollingWheelFocusTriggers() const;
    QVariantList defaultScrollingWheelFocusTriggers() const;
    QVariantList scrollingWheelViewTriggers() const;
    QVariantList defaultScrollingWheelViewTriggers() const;
    bool wheelTriggersCollide() const;

    void setAlwaysReinsertIntoStrip(bool enabled);
    void setScrollingDragInsertTriggers(const QVariantList& triggers);
    void setScrollingWheelFocusTriggers(const QVariantList& triggers);
    void setScrollingWheelViewTriggers(const QVariantList& triggers);

Q_SIGNALS:
    void alwaysReinsertIntoStripChanged();
    void scrollingDragInsertTriggersChanged();
    void scrollingWheelFocusTriggersChanged();
    void scrollingWheelViewTriggersChanged();
    void wheelTriggersCollideChanged();

private:
    ISettings* m_settings = nullptr;
    /// Cached derived boolean; see the twin members of TilingTriggers
    /// for the emit-on-flip rationale.
    bool m_lastAlwaysReinsertIntoStrip = false;
    /// Cached AlwaysActive-stripped trigger list (master-flag toggles leave
    /// the QML-facing stripped list identical).
    QVariantList m_lastScrollingDragInsertTriggers;
    /// Cached collision verdict, so the banner only announces a real flip.
    bool m_lastWheelTriggersCollide = false;
};

} // namespace PhosphorPlacementSettings
