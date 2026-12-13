// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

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
    bool settings = false;
};

/// The held signals of @p settings while a ScreenRenameHold is open, or
/// nullptr when none is (screenrenamehold.cpp).
HeldRenameSignals* heldRenameSignals(const Settings* settings);

} // namespace detail

} // namespace PhosphorEngineRuntime
