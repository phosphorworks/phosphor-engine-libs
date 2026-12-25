// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "enginetarget.h"

#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QJsonArray>
#include <QList>
#include <QString>

#include <expected>
#include <optional>

namespace PhosphorEngineRuntime {
class EngineRuntime;
}

// The changes that a client gives to the target `assignments`. Each list is read
// as a whole before anything changes, and its first fault refuses all of it.

namespace PhosphorPlacementIpc {

/// What is wrong in a list.
struct ListFault
{
    QString message;
    /// The position of the change
    int index = -1;
    /// The member of the change, or empty for all of it
    QString path = {};
};

/// The mode with the name of Mode.
std::optional<PhosphorZones::AssignmentEntry::Mode> modeFromName(const QString& name);

/// The ID of a layout, an algorithm or a template as the engine stores it for the mode, or nothing when no such one
/// exists.
std::optional<QString> knownLayout(const PhosphorEngineRuntime::EngineRuntime& engine,
                                   PhosphorZones::AssignmentEntry::Mode mode, const QString& id);

/// The entries for the engine. Each one keeps what the context has for the other
/// modes. A context whose assignment exists already can have a screen, a desktop or
/// an activity that is gone.
std::expected<QList<PhosphorZones::LayoutRegistry::AssignmentUpdate>, ListFault>
readAssignmentChanges(const PhosphorEngineRuntime::EngineRuntime& engine, const QJsonArray& changes, bool sessionOnly);

std::expected<QList<PhosphorZones::LayoutRegistry::QuickSlotEdit>, ListFault>
readSlotChanges(const PhosphorEngineRuntime::EngineRuntime& engine, const QJsonArray& changes);

/// Gives the layout of the number key to the desktop that the screen shows, in the
/// current activity. It is a layout switch, so the user setting for them decides
/// whether it is saved.
Outcome<void> applySlot(const PhosphorEngineRuntime::EngineRuntime& engine, PhosphorZones::AssignmentEntry::Mode mode,
                        int slot, const QString& screen);

} // namespace PhosphorPlacementIpc
