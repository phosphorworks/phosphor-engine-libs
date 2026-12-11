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

/// The tiling trigger list: the drag re-insert triggers of the Triggers card
/// on Tiling > Window. That page gives it to its QML as its `triggers` part
/// (ConfigPage::parts). The tiling twin of SnappingTriggers and
/// ScrollingTriggers.
///
/// The list is not a plain setting of the page: it has a hand-written setter
/// that converts between the storage form and the Qt bitmask that the QML
/// widgets take (TriggerUtils). It also carries the derived
/// `alwaysReinsertIntoStack` switch (the AlwaysActive sentinel stored inside
/// the list).
///
/// Dirty tracking: the list is Q_PROPERTY on Settings, so the meta-object loop
/// of SettingsSession already drives the dirty mark. This object only
/// forwards the change signal to QML, and caches the derived values so that
/// they fire only when they change.
class TilingTriggers : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool alwaysReinsertIntoStack READ alwaysReinsertIntoStack WRITE setAlwaysReinsertIntoStack NOTIFY
                   alwaysReinsertIntoStackChanged)
    Q_PROPERTY(QVariantList autotileDragInsertTriggers READ autotileDragInsertTriggers WRITE
                   setAutotileDragInsertTriggers NOTIFY autotileDragInsertTriggersChanged)
    Q_PROPERTY(QVariantList defaultAutotileDragInsertTriggers READ defaultAutotileDragInsertTriggers CONSTANT)

public:
    explicit TilingTriggers(ISettings& settings, QObject* parent = nullptr);

    bool alwaysReinsertIntoStack() const;
    QVariantList autotileDragInsertTriggers() const;
    QVariantList defaultAutotileDragInsertTriggers() const;

    void setAlwaysReinsertIntoStack(bool enabled);
    void setAutotileDragInsertTriggers(const QVariantList& triggers);

Q_SIGNALS:
    void alwaysReinsertIntoStackChanged();
    void autotileDragInsertTriggersChanged();

private:
    ISettings* m_settings = nullptr;
    /// Cached alwaysReinsertIntoStack state so the
    /// `autotileDragInsertTriggersChanged → alwaysReinsertIntoStackChanged`
    /// forwarder only fires when the derived boolean actually flips.
    bool m_lastAlwaysReinsertIntoStack = false;
    /// Cached AlwaysActive-stripped trigger list. Toggling only the
    /// master `alwaysReinsertIntoStack` flag flips the sentinel
    /// modifier but leaves the QML-facing stripped list identical,
    /// so we only emit `autotileDragInsertTriggersChanged` when the
    /// stripped form actually differs.
    QVariantList m_lastAutotileDragInsertTriggers;
};

} // namespace PhosphorPlacementSettings
