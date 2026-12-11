// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

namespace PhosphorPlacementSettings {

/**
 * @brief Utility functions for converting between DragModifier enum and Qt::KeyboardModifier bitmask
 *
 * These are used by the KCM to convert between the internal DragModifier enum
 * (stored in settings) and the Qt::KeyboardModifier bitmask (used by UI components).
 */
namespace ModifierUtils {

/**
 * @brief Convert DragModifier enum value to Qt::KeyboardModifier bitmask
 * @param enumValue DragModifier enum value (0=None, 1=Shift, 2=Ctrl, etc.)
 * @return Corresponding Qt::KeyboardModifier bitmask
 */
int dragModifierToBitmask(int enumValue);

/**
 * @brief Convert Qt::KeyboardModifier bitmask to DragModifier enum value
 * @param bitmask Qt::KeyboardModifier bitmask
 * @return Corresponding DragModifier enum value
 *
 * For bitmasks that don't exactly match a DragModifier enum value,
 * this returns the closest match (e.g., Ctrl+Alt+Shift+Meta -> Ctrl+Alt+Meta).
 */
int bitmaskToDragModifier(int bitmask);

} // namespace ModifierUtils

} // namespace PhosphorPlacementSettings
