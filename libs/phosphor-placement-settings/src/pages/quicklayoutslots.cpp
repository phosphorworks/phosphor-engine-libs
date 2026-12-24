// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "quicklayoutslots.h"

#include "pages/pagekeys.h"
#include "services/layoutstore.h"
#include "services/stagingservice.h"

#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/LayoutRegistry.h>

namespace PhosphorPlacementSettings {

QuickLayoutSlots::QuickLayoutSlots(LayoutStore& layouts, const Settings& settings, StagingService& staging, int mode,
                                   QObject* parent)
    : QObject(parent)
    , m_layouts(layouts)
    , m_settings(settings)
    , m_staging(staging)
    , m_mode(mode)
{
    connect(&m_layouts, &LayoutStore::layoutsChanged, this, &QuickLayoutSlots::layoutsChanged);
    connect(&m_settings, &Settings::autoAssignAllLayoutsChanged, this, &QuickLayoutSlots::autoAssignAllLayoutsChanged);
}

int QuickLayoutSlots::mode() const
{
    return m_mode;
}

QVariantList QuickLayoutSlots::layouts() const
{
    return m_layouts.layouts();
}

bool QuickLayoutSlots::autoAssignAllLayouts() const
{
    return m_settings.autoAssignAllLayouts();
}

QString QuickLayoutSlots::layoutId(int slotNumber) const
{
    if (slotNumber < 1 || slotNumber > QUICK_LAYOUT_SLOT_COUNT)
        return {};
    QString staged;
    if (m_staging.stagedQuickSlot(m_mode, slotNumber, staged))
        return staged;
    // Quick slots live in quicklayouts.json, loaded and watched locally by
    // LayoutRegistry so reads never block on D-Bus and work with the daemon down.
    const auto mode = static_cast<PhosphorZones::AssignmentEntry::Mode>(m_mode);
    return m_layouts.registry().quickLayoutSlots(mode).value(slotNumber);
}

void QuickLayoutSlots::setLayoutId(int slotNumber, const QString& layoutId)
{
    if (slotNumber < 1 || slotNumber > QUICK_LAYOUT_SLOT_COUNT)
        return;
    m_staging.stageQuickSlot(m_mode, slotNumber, layoutId);
    // The owner marks the page dirty and emits slotsChanged on every part:
    // the staged value has no NOTIFY of its own, so without it the slot cards
    // never re-read, and the pick reverted on screen at the next model
    // rebuild while Apply still wrote it.
    Q_EMIT edited();
}

QString QuickLayoutSlots::shortcut(int slotNumber) const
{
    if (slotNumber < 1 || slotNumber > QUICK_LAYOUT_SLOT_COUNT)
        return {};
    // The quick-layout shortcuts are config-backed, so the live sequence comes
    // from the store that the user's rebind writes to. The schema registers
    // the factory sequence as the key's default, so an untouched slot still
    // reads back Meta+Alt+N. The getter is 0-based (it indexes the same slot
    // array ShortcutManager walks), while slots are 1-based at every UI and
    // D-Bus surface.
    return m_settings.quickLayoutShortcut(slotNumber - 1);
}

} // namespace PhosphorPlacementSettings
