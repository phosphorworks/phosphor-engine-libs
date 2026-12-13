// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorZones/AssignmentEntry.h>

#include <QHash>
#include <QStringList>

namespace PhosphorEngineRuntime {

class Settings;

namespace detail {

/// The signals that ScreenRenameHold::begin holds until ScreenRenameHold::end.
struct HeldRenameSignals
{
    bool zoneSelector = false;
    bool stripSelector = false;
    bool autotile = false;
    bool snapping = false;
    bool scrolling = false;
    bool namedEntries = false;
    bool virtualScreens = false;
    bool settings = false;
    // The disable lists of each mode at the outermost begin, in canonical
    // form. Their entries name the screen, and the rule rename changes them
    // with no signal of its own, so the end compares them.
    QHash<PhosphorZones::AssignmentEntry::Mode, QStringList> disabledMonitors;
    QHash<PhosphorZones::AssignmentEntry::Mode, QStringList> disabledDesktops;
    QHash<PhosphorZones::AssignmentEntry::Mode, QStringList> disabledActivities;
};

/// The held signals of @p settings while a ScreenRenameHold is open, or
/// nullptr when none is (screenrenamehold.cpp).
HeldRenameSignals* heldRenameSignals(const Settings* settings);

} // namespace detail

} // namespace PhosphorEngineRuntime
