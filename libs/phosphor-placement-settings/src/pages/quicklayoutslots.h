// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>

class QDBusMessage;

#include "placementsettingsnamespace.h"

namespace PhosphorEngineRuntime {
class Settings;
}

namespace PhosphorPlacementSettings {

class LayoutStore;
class StagingService;

/// The quick layout slot @p slotNumber of @p wireMode from a getQuickLayoutSlot
/// reply. Empty, with a warning, when the reply carried nothing usable. A
/// successful reply for an empty slot carries one empty argument and gives
/// an empty id with no warning.
QString quickSlotFromReply(const QDBusMessage& reply, int wireMode, int slotNumber);

/// The quick layout slots of one placement mode: the nine Meta+Alt+digit
/// slots, each holding a layout of that mode. A Quick Shortcuts page gives it
/// to QuickLayoutSlotsCard as its `quickLayoutSlots` part (ConfigPage::parts).
///
/// The slots are not config. The daemon keeps them, and an edit stages in
/// StagingService until Save. The part reads the staged pick first, then the
/// daemon's slot, and announces an edit with edited(). The part is also the
/// source of LayoutComboBox, which reads `layouts`, `autoAssignAllLayouts`
/// and `layoutsChanged`.
class QuickLayoutSlots : public QObject
{
    Q_OBJECT

    /// The wire mode of the slots (QuickSlotMode* in
    /// pages/pagekeys.h): 0 snapping, 1 tiling, 2 scrolling.
    Q_PROPERTY(int mode READ mode CONSTANT)
    /// The layouts that a slot can hold, as LayoutStore::layouts.
    Q_PROPERTY(QVariantList layouts READ layouts NOTIFY layoutsChanged)
    /// Settings::autoAssignAllLayouts, for the badge of the layout previews.
    Q_PROPERTY(bool autoAssignAllLayouts READ autoAssignAllLayouts NOTIFY autoAssignAllLayoutsChanged)

public:
    QuickLayoutSlots(LayoutStore& layouts, const Settings& settings, StagingService& staging, int mode,
                     QObject* parent = nullptr);

    int mode() const;
    QVariantList layouts() const;
    bool autoAssignAllLayouts() const;

    /// The layout of slot @p slotNumber (1 to 9): the staged pick, else the
    /// daemon's. Empty for an empty slot or a slot out of range.
    Q_INVOKABLE QString layoutId(int slotNumber) const;
    /// Stages @p layoutId for slot @p slotNumber until Save. An empty id
    /// clears the slot.
    Q_INVOKABLE void setLayoutId(int slotNumber, const QString& layoutId);
    /// The shortcut of slot @p slotNumber, for example "Meta+Alt+1". The
    /// shortcut is the same in every mode.
    Q_INVOKABLE QString shortcut(int slotNumber) const;

Q_SIGNALS:
    void layoutsChanged();
    void autoAssignAllLayoutsChanged();
    /// A slot of any mode changed: an edit, a reset, a discard or a change in
    /// the daemon. The owner of the staging emits it on each part.
    void slotsChanged();
    /// setLayoutId staged an edit.
    void edited();

private:
    LayoutStore& m_layouts;
    const Settings& m_settings;
    StagingService& m_staging;
    const int m_mode;
};

} // namespace PhosphorPlacementSettings
